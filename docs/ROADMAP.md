# Roadmap

Each phase ends with something that can be demonstrated. Faithfulness is measured against the original game (see "Parity testing" below), not judged by eye.

## Phase 0: game data formats *(complete)*

Read every file type the game ships, and write the ones that tools will need. Each format gets a spec, unit tests and an integration test against the real install.

- [x] VPK archives (`packNNN.vpk`), including the directory-index variant
- [x] Virtual filesystem with loose-file and pack override order
- [x] Textures: `.tth`/`.ttz` pairs and embedded VTF 7.1, with DXT/RGB decoding to RGBA8
- [x] Loose `.tga` and `.png` images (reader; not yet wired into the virtual filesystem's texture loading)
- [x] Materials: `.vmt` and the KeyValues text syntax
- [x] Shaders: catalogue of every shader, parameter and proxy (`openbl-cli mat catalogue`, docs/formats/shaders.md, proxies.md)
- [x] Shaders: proxy captures from the original (9 stations); `LinearRamp` and `AnimatedTexture` timing confirmed ([PROXY_CAPTURE.md](PROXY_CAPTURE.md))
- [x] Models: `.mdl` v2531 geometry, bones, skins, textures; `.vtx` v107 triangle lists and LODs
- [x] Animations: descriptions, sequences, include models, run-length channel decoding, root-relative spine rotation, skinning matrices
- [x] Animations: blend grids and pose parameters, events, movement (root motion), fade times, Bloodlines melee hit data
- [x] Animations: facing and movement conventions (+x forward, move_yaw clockwise)
- [x] Animations: sequence layers, melee combo links (dodge, blocked reaction, next attack, follow-up), attack directions, combo window
- [x] Models: hitboxes, attachments, flex controllers and rules, mesh flexes (which vertices), mouths, IK chains, surface property
- [x] Models: packed normal tables for quantized vertices (closed form, recovered from the data)
- [x] Models: flex vertex deltas (packed directions with byte lengths; a float form on one model)
- [x] Models: cloth layout (particles, constraints, triangles, edges, per-vertex binding, collision capsules, per-LOD table)
- [x] Physics: `.phy` solids, convex pieces (bounding-tree walk), model-space conversion, text block
- [x] Physics: typed `.phy` text (solids, ragdoll constraints, joint merges, break pieces); ragdoll limits measured as rotations about the child bone's axes from the bind pose
- [x] Physics: collision hulls for map brushes (bevel sides skipped), cross-checked against the compiled world collision
- [x] Maps: `.bsp` v17 geometry, faces, displacements, lightmap data, static props, entities, pakfile
- [x] Maps: BSP nodes and leafs (line-of-sight traces), world lights
- [x] Maps: full leafs, brushes and sides, visibility (PVS/PAS), areas and area portals, cubemaps, detail props and their lighting, collision (IVPS and MOPP), vertex normals, primitives (crack-free triangulation), leaf water data
- [x] Maps: displacement lightmap sample positions (lump 34)
- [x] Maps: decals from `infodecal` entities on world and brush-entity faces (95.5% placed), rendered with lightmaps and DecalModulate
- [x] Coverage report: `openbl-cli fs coverage` lists every extension in the game data with its status
- [x] AI node graphs: `.ain` (text in Bloodlines) and `.loc`
- [x] Dialogue: `.dlg`. Lip-sync: `.lip`. Choreography: `.vcd`
- [x] `vdata` text tables parse (KeyValues with block comments, `\"` escapes, recovery from the shipped typos); catalogued in docs/formats/text_data.md
- [x] Typed loaders for the `vdata/system` rule tables: stats, feats, clan/NPC templates with inheritance, quests, vendors, discipline powers, leveling, histories, item tables
- [x] Typed loaders for the flat parameter tables: path lookup (rules), rule tables, trait effects, reactions, stealth grids, dice rolls, dispositions
- [x] Particle system definitions parse (`particles/*.txt`, 1,594 files)
- [x] Particle definitions: typed blocks and keyframe curves (`min~max`, `(t)`, `!`), sprites and child emitters resolved ([particles.md](formats/particles.md))
- [x] Facial expressions: `.vfe` and `expressions/*.txt`
- [x] Sound schemes (`sound/schemes/*.txt`)
- [x] Sound: `.wav` decoding (PCM and Microsoft ADPCM); `.sfk`/`.pk` identified as editor leftovers
- [x] Sound: `.mp3` decoding (minimp3, CC0); all 5,171 voice lines decode
- [x] Video: `.bik` container parser and decoding via FFmpeg libavcodec (LGPL, dynamic); all four intro movies decode
- [x] UI layouts and localisation: `.res`, `scripts/dialog_*`, `resource/gameui_english.txt` (UTF-16)
- [x] Fonts: `.fnt` bitmap fonts (glyph maps, pages, metrics)
- [x] `.bmp`: uncompressed bitmaps (the 25 shipped files are face-poser toolbar icons)
- [x] Key binding lists and `liblist.gam`
- [x] Special text formats: experience table, credits, sentences, titles, DSP presets
- [x] Console scripts: `.cfg`, `valve.rc` (commands), `settings.scr` (server-options layout)
- [x] Save games: `.sav` container and `.HL1` map state (self-describing records, entity table, globals, event queue, physics headers, Python pickles)
- [x] Save games: `.HL2` client state (client entities, decals), `.HL3` transition lists, restricted pickle reader, entity trailing data, name-table hash, writer with byte-exact record round trip
- [x] Save games: the original game loads a save written by OpenBL
- [x] Python: the engine embeds Python 2.1 (`.pyc` magic 60202); every compiled script has its source shipped (docs/formats/python.md)

## Phase 1: rendering and map viewer *(in progress)*

- [x] Window and input (SDL3)
- [x] Rendering hardware interface (RHI) with a Vulkan 1.3 backend
- [x] Viewer with free-fly camera and screenshot capture (draws a textured test cube)
- [ ] Direct3D 12 backend (shaders are already HLSL; add DXC for DXIL)
- [ ] Run the renderer clean under the Khronos validation layer
- [x] Map world geometry and brush entities, textured, with baked lightmaps (style 0)
- [x] Materials: patch materials, pakfile overrides, alpha test, translucency, self-illumination, two-layer blends
- [x] Static props and `prop_*` entities (LOD 0, default body group, skins)
- [x] Prop lighting: per-vertex ambient cube from visible style-0 world lights (BSP line-of-sight test)
- [x] Prop lighting: indirect light gathered from the surrounding lightmaps (162 traced rays), fitted to original-game captures
- [x] Model lighting from the original's shaders (`vertexlit_and_unlit_generic_vs20`): two local lights per model, evaluated per vertex (per pixel with a normal map) with Lambert, attenuation and spot cones; the rest in the ambient cube; the sun where the sky is seen, and sky ambient light in the gathered indirect light ([RENDERING.md](RENDERING.md#models-vertexlitgeneric))
- [x] Prop lighting: the original's lighting state and static-prop bake read from `engine.dll` and `StudioRender.dll` (indirect light times each surface's reflectivity, the two brightest lights ranked without their spot cones, ranges and cone limits per vertex); `sm_pier_1`'s arcade front now within 1% of the original (was 1.4–1.5× darker) ([RENDERING.md](RENDERING.md#models-vertexlitgeneric))
- [x] Model lighting follows light styles: styled lights compete for the two local lights at their style's current brightness, re-chosen when a style changes, as in `engine.dll` (whose static-prop bake turned out not to be drawn) ([RENDERING.md](RENDERING.md#models-vertexlitgeneric))
- [ ] Prop lighting: confirm in more rooms and outdoors, and beside a flickering light; the shader's range term w
- [ ] Model lighting: compare near strong lights with the running game (`sm_hub_1`: the NPCs at the burning barrel, lamp posts, the 3D skybox's parking structure)
- [x] Light styles: all lightmap styles drawn, weighted per style (animated Quake patterns at 10 letters/s; switchable styles 32+ on unless all their lights start dark); props include styled world lights
- [ ] Light styles: toggling switchable lights at runtime (needs entity I/O, Phase 2)
- [x] 2D skybox
- [x] 3D skybox (`sky_camera` area drawn at 1/scale behind the world) and distance fog from `worldspawn`; skybox fog confirmed against the original
- [x] Fog strength measured on `ch_hub_1` and `sm_hub_1`: 1 − (1 − f)² of the linear fog (within 0.05 of the original)
- [x] Water, following the original's DX9 water shaders: reflection and refraction render targets per water plane (oblique clipping at the surface), dudv distortion projected from world units, (1 − cos)⁴ Fresnel, water fog by the view ray's length under the surface; warp amplitude checked against the `ch_lotus_1` pool capture ([RENDERING.md](RENDERING.md))
- [x] Water from below: the surface drawn with its `$bottommaterial` (`WaterWarp` is the water shader by another name), refraction of what is above and reflection of what is below, underwater fog around an eye in a water leaf; compared with `hw_warrens_4` captures ([RENDERING.md](RENDERING.md#water-water))
- [ ] Water: the surface from below is about 0.6 as bright as the original's; expensive water in the 3D skybox (reflections compared: OpenBL's are deliberately stronger than the original's at grazing angles)
- [x] Environment maps on the world: cube maps from the map pakfile (RHI cube textures), added after lighting with tint, contrast, saturation and the three mask kinds, as the original's DX9 shader does; road brightness checked on `sm_hub_1`; viewer `--no-envmap`
- [x] Environment maps on props and characters (`VertexLitGeneric`), nearest cubemap per model; checked on the `sm_hub_1` manhole
- [x] Environment maps: `$fresnelreflection` (unused; default none), `$envmapmode` (not read by the shaders), sphere maps resampled to cubes, cheap water (`$forcecheap`, distance blend; works in the 3D skybox)
- [x] Translucent sorting: one queue in the original's BSP order (world surfaces by node or nearest leaf, entities in the nearest leaf they touch, farthest first) across the world, props, characters and sprites ([RENDERING.md](RENDERING.md#translucent-order))
- [x] Static prop fades, read from `engine.dll`: linear in the squared distance from the main camera, used in every view; viewer `--no-prop-fade`
- [x] Particle effects in the translucent queue, one item per effect
- [ ] Static prop fades: compare with the running game
- [x] Sprites (`env_sprite`): render modes, colour and amount, orientation modes, depth-tested glows hidden only when the world blocks their centre (lamp-globe glows drawn, as the original does); viewer `--no-sprites`
- [x] Sprites: world glows (`rendermode` 9), the fast pulse (`renderfx` 2), and the `PlayerProximity`, `LampBeam` and `LampHalo` fades (formulas read from `client.dll`); glows keep their world size (confirmed in the client code)
- [x] Sprites checked against the original on `sm_hub_1` with `r_drawsprites` on/off captures: colour mode, additive, lamp-globe glows and the skyline light cones, within about 7% except a faint glow excess close to a lamp and cones at 0.87 ([RENDERING.md](RENDERING.md#sprites-env_sprite))
- [ ] Sprites: scripts switching sprites on and off (traffic lights; needs entity I/O, Phase 2); scale animations
- [x] Visibility culling: PVS and frustum per view for world batches (faces grouped by cluster), props, characters, sprites and particles; characters out of the main PVS not animated; 4–5× faster frames on `sm_hub_1` ([RENDERING.md](RENDERING.md#visibility)); viewer `--no-cull`
- [x] Visibility: area portals (`func_areaportal` with `StartOpen` 0, mostly behind doors, closed; windows open), translucent world faces and decals culled; viewer `--no-area-portals` ([RENDERING.md](RENDERING.md#visibility))
- [x] Area portal windows: the `func_areaportalwindow`'s target brush fades with the viewer's distance (`FadeStartDist`, `FadeDist`, `TranslucencyLimit`), as in Source; `sm_pier_1`'s arcade doorway checked against a capture ([RENDERING.md](RENDERING.md#visibility))
- [ ] Visibility: portals opening and closing with doors (Phase 2), window portals closing beyond `FadeDist`; a faint culled/unculled difference on one `sm_warehouse_1` view
- [x] Bump-mapped world surfaces: `$bumpmap` faces lit from their three directional lightmaps with the original's basis and weighted average ([RENDERING.md](RENDERING.md#bump-mapped-lightmaps)); viewer `--no-bump`
- [x] Bump-mapped envmap reflections (tangent frame from the texture axes, normal-map alpha mask) and bump-mapped `WorldVertexTransition` blends ([RENDERING.md](RENDERING.md#bump-mapped-lightmaps))
- [x] Normal maps on models: the ambient cube per pixel about the bumped normal, bumped envmap reflections; MDL tangents ([RENDERING.md](RENDERING.md#normal-maps-on-models))
- [ ] Bump maps: compare with the original (Warrens, temple, `sp_soc_3` tunnels, the temple's gold Buddha)
- [x] Detail textures (`$detail`, multiplied in at 2× on encoded colour; world, props, characters). No shipped map uses one: only shader tests and the cracked breakable glass ([RENDERING.md](RENDERING.md#world-surfaces-lightmappedgeneric))
- [x] Detail props: the `dprp` models baked into world-space buffers per material with their stored light, culled by cluster ([RENDERING.md](RENDERING.md#detail-props)); viewer `--no-detail-props`
- [ ] Detail props: compare with the running game (unlit grass modulated by its stored light; draw distance and fade)
- [x] Ropes and cables (`keyframe_rope`, `move_rope`): chains at rest drawn as camera-facing strips with the `Cable` shader's lighting and normal-map shading; sag fitted against an `sm_hub_1` capture ([RENDERING.md](RENDERING.md#ropes-and-cables)); viewer `--no-ropes`
- [ ] Ropes: compare a single-span rope with the running game (whole-chain slack or a fixed fraction); `Type`, ropes moving between keyframes
- [x] Character shadows, as observed in the original (`cl_v_shadows` on and off): one per character away from its brightest light when strong enough, a silhouette drawn into a render target and projected onto the world only, bluish shadow colour and falloff measured on `sm_hub_1` ([RENDERING.md](RENDERING.md#character-shadows)); viewer `--no-shadows`
- [ ] Character shadows: how the original picks the light and tilts the shadow (fitted on two scenes), shadows of moving characters
- [ ] Cheap water: compare with the original (the open sea around `la_dane_1`)
- [x] Parity tooling: viewer shot lists (`--shots`, `--fov`, `--size`), `openbl-cli image compare` (see docs/PARITY.md)
- [x] Lightmap brightness measured against original-game captures: base × luxel in linear terms (scale 1.0, was 2.3); capture method verified; `--fov` follows the game's 4:3-horizontal convention ([PARITY.md](PARITY.md))
- [x] Tool materials: faces hidden by their texinfo flags and by brush-entity class (triggers, dust motes, particle volumes) instead of by the `tools/` prefix; draws the `tools/black` ceiling-fan rod in `sp_tutorial_1` ([RENDERING.md](RENDERING.md#world-surfaces-lightmappedgeneric))
- [x] Gamma-space blending: plain 8-bit targets, shaders encode their output, so translucent surfaces, decals and particles blend on encoded values like the original
- [x] Pure gamma 2.2 shading: textures sampled as stored, decoded with x^2.2 and encoded with x^(1/2.2) in the shaders; the `sp_tutorial_1` world within 2% of the original's encoded brightness (was 0.71 in blue); prop indirect light refitted to 0.15 ([RENDERING.md](RENDERING.md#world-surfaces-lightmappedgeneric))
- [x] Static models in maps
- [x] Skinned and animated models: GPU skinning (per-draw bone data), NPCs from map entities playing their first `ACT_IDLE` sequence
- [x] Animation: blend grids across pose parameters, fades between sequences, viewer `--npc-sequence`/`--pose` ([ANIMATION.md](ANIMATION.md))
- [x] Eyes: irises drawn over the eyeball from the eye mesh's front projection, sized from the original
- [x] Eyes looking at a target: each iris projected toward a view target as StudioRender's `R_StudioEyeballPosition` does (the eyeball's up, forward, z offset and iris scale), the lids following the gaze (`R_StudioEyelidFACS`); NPCs talked to look at the player and glance aside every few seconds as their disposition's `EyeTarget` has it ([RENDERING.md](RENDERING.md#eyes-eyes), [ANIMATION.md](ANIMATION.md#eyes))
- [x] Facial flexes: controllers through the flex rules and mesh-flex ramps to GPU vertex offsets; viewer `--flex`
- [x] Animation: flex normal offsets (creases shade as faces move)
- [ ] Animation: sequence layers (all weapon overlays; need weapons and a look at combat in the original), root motion, flex drivers (expressions, lip-sync; Phase 2); eye glints
- [x] Free-fly map viewer on Windows: the cursor held while looking, position, angles and frame rate in the title, **C** copies the view as `--pos`/`--angles` (and a `--shots` line), **P** pauses the scene clock
- [ ] Free-fly viewer on Linux (SDL3 and Vulkan, untried)
- [x] Material proxies at runtime: Sine, LinearRamp, noise, arithmetic chains, AnimatedTexture (base and water normal frames), TextureScroll, TextureTransform, driving the base texture transform, `$color`/`$alpha` and `$selfillumtint` on the world and props; `--time` for fixed-clock renders
- [x] Material proxies: characters, `UnlitTwoTexture` second layer with `$texture2transform` (TV scanlines), `--sequence` frame captures
- [ ] Material proxies that need missing features: GlobalWetness (environment maps are done; needs rain), TextConsole (needs the terminal UI); confirm the ones the captures could not show (security-camera `Sine`, sprite fades, `GlobalWetness` in rain, ticker scroll speed)
- [x] Render-to-texture monitors (`func_monitor` + `point_camera`, aimed by `look_dest`): render targets in the RHI, one per visible monitor; checked against the hospital and haven TV captures
- [x] `StartHidden` entities are not drawn (brush entities, props, NPCs); `--show NAME` overrides it for a brush entity
- [ ] Monitors: confirm the camera `FOV` convention, picture brightness and render-target size; cameras parented to moving props
- [x] Particle simulation and rendering: active `env_particle` effects, emitters, curves, motion, premultiplied sprites ([PARTICLES.md](PARTICLES.md))
- [x] Particles: collisions (splash and flat decal particles where drops land), precipitation following the viewer under open sky (`attach_type` 11, `bounds`), `ramp_scale`, `func_particle` volumes ([PARTICLES.md](PARTICLES.md))
- [ ] Particles: calibrate units and colour scale on more captures (one done: barrel fire), rain streaks 1.6× as bright as the original's (count and length match), bouncing (`self`) and `vdecal` collisions, refraction, script-started effects, fire light
- [x] Decals: faces just behind the decal, displacements, and props (`$modelmaterial`); 4,520 of 4,609 on the world plus a few on props
- [x] Decals: the original's placement rule read from `engine.dll` (within 4 units of a face's plane; displacements by bounds overlap); the remaining ~85 float too far from any surface for the original to draw them either; displacements now follow the original ([formats/maps.md](formats/maps.md#decals-infodecal))
- [ ] Decals: `DecalModulate` on props; confirm orientation against the original
- [x] Cloth simulation for hair and clothing on characters: Verlet particles with the model's constraints (second group as minimum distances), capsules, shape pull; viewer `--no-cloth` ([ANIMATION.md](ANIMATION.md))
- [ ] Cloth: props, once physics and scripts move them (at rest they settle within about 1 unit of their authored shape; the only animated ones are `ch_temple_2`'s hidden broken panels; [ANIMATION.md](ANIMATION.md#cloth)); the unknown piece parameter and settings records, comparison with the running game
- [ ] Animation: confirm the third fade time (+620) and the last two combo-window values in the running game

## Phase 2: simulation core

- [x] Entity I/O on the server (`src/sim`): every map entity created (unknown classes inert), outputs with delays, fire counts, wildcard and `!activator`/`!caller` targets and Bloodlines' Python field; Kill, ScriptHide/ScriptUnhide, FireUser, AddOutput; `logic_auto`, `logic_relay`, `logic_timer`, switchable lights. All 101 maps run ([formats/maps.md](formats/maps.md#entities))
- [x] The viewer runs the server: the renderers draw its state (hidden and shown entities, sprites switched on and off, model skins, switchable light styles in lightmaps and model lighting); `sm_hub_1`'s traffic lights cycle; `env_sprite`, `Skin`; `openbl-cli sim MAP` traces the I/O
- [x] Doors and movers: `func_door` (slides by its size along its direction, less `lip`), `func_door_rotating` (swings about its origin and axis), linked doors, wait and auto-close, OnOpen/OnFullyOpen/OnClose/OnFullyClosed, `func_rotating`, `func_areaportal` opening and closing with its door; parented entities (door knobs) carried by their parents; the world shader draws moved brush entities through their transform; viewer `--input TARGET,INPUT[,PARAM[,DELAY]]`
- [x] Movers: `func_movelinear` (the shipped maps' 33 lifts and platforms: Open, Close, SetPosition, SetSpeed, its outputs and sounds); the doors' sounds are `sndscheme_openable.txt`'s (done earlier); the original's doors move at a constant speed (`CRotDoor::DoorGoUp` sets the move time as the angle over the speed, `0x100f2fc0`), so there is no easing to match; no shipped map has a train, track or platform entity
- [ ] Movers: `func_movelinear`'s loop sound and block damage; moved brush entities keep their closed-pose lightmaps and decals
- [ ] Client/server entity system, with single-player running as a local server: a replication interface between them (today the state is copied in-process)
- [ ] Data-driven registries for clans, disciplines, feats, items and NPC types (see ARCHITECTURE.md)
- [x] Collision: swept-box traces through brushes (BSP tree, bevels), displacements and brush entities in their current pose; `openbl-cli bsp trace`
- [x] The player: Source-style ground movement (friction, acceleration, gravity, sliding along walls, 18-unit steps, staying on the ground down stairs, jumping, crouching), spawned above `info_player_start`; `!player` targets it; viewer **V** walks, `--walk`. Every map's start walks 2 s in 8 directions without entering solid
- [x] Touch triggers: `trigger_once`, `trigger_multiple` (OnTrigger again every `wait` seconds while touched), `trigger_teleport`; OnStartTouch/OnEndTouch, Enable/Disable/Toggle, StartDisabled, hidden triggers inactive. 256 of 267 touchable `trigger_once` volumes with room to stand fire with the player in them
- [x] Use (**E** in the viewer while walking): the nearest usable thing within 96 units of the eye (a brush entity the ray hits, or a small prop it passes within 12 units of); doors with "use opens" toggle and swing away from the player unless one-way, locked ones refuse; door knobs use their door; `func_button` (OnPressed/OnIn, OnOut after `wait`, locked), `prop_button`, `prop_switch`
- [x] Level changes: `trigger_changelevel` (touched unless spawnflag 2; fired by doors opening, `ChangeNow`, by its `ChangeLevel` input and scripts' `ChangeMap`; never used), `OnChangeLevel`; the player arrives at the same place relative to the landmark, with their character; `game::Session` keeps every visited map's world, so a map is as the player left it, and `logic_auto`'s `OnMapLoad` fires on every entry; the viewer and `openbl-cli sim` follow level changes. All 331 doors checked: 18 lead to the taxi, 6 to travel screens or cut maps ([formats/maps.md](formats/maps.md#level-changes))
- [x] Health, damage and death: Health counts damage, as `vampire.dll` keeps it; plain damage (`trigger_hurt`: three seconds' damage every 3 s, burns aggravated, `OnHurtPlayer`) and dice damage soaked by Fortitude and the soak feats (falls: a die per 20 units past 240; the player falls at 0.75 of `sv_gravity`); the slow healing (a point every 2 s, 4.4 s while aggravated damage is left) and Blood Healing; `MakePlayerUnkillable`; `OnPlayerTookDamage`, `OnPlayerKilled`; the health bar's level and colour from `client.dll`, aggravated damage in amber; checked against captures of the original (the tutorial's fire, healing, falls); the death sign (placed from a capture), then the main menu ([scripting/damage.md](scripting/damage.md))
- [x] Death: the body a ragdoll, the death camera circling it (the original has no red flash on a hit)
- [x] Damage effects: burning, freezing and shocks on the body and the player's screen
- [x] Frenzy: the checks (big hits, hunger, scripts' inputs) against Humanity with the blood's and `Frenzy_Check_Mod`'s weight, the cooldowns, the clan's effect and the messages for ten seconds, the no-frenzy areas; the viewer's Beast runs the player at the nearest NPC along the nav graph, feeds or strikes, the view red ([scripting/frenzy.md](scripting/frenzy.md))
- [ ] Frenzy: the shadow's hunt with no one near (the NPCs' patrol-point hunt, unbuilt), the FrenzyBar (its value never written as far as read; wants footage of a frenzy), the RedVision post effect proper ([scripting/frenzy.md](scripting/frenzy.md))
- [x] Damage: blasts' throw of the player (`DMG_BLAST`: away from the attacker at the damage × 50, 200 to 1000, played as a flying knockback; `la_ventruetower_2`'s explosion trigger); `trigger_hurt`'s `damagevelocitymag` moves physics objects only, never the player ([scripting/damage.md](scripting/damage.md#trigger_hurt))
- [x] NPC throwing attacks: the Chang brothers' energy balls (thrown from the hand at the sequence's 0.591, 800 units a second up at 45°, steered toward the player for 0.65 s, 800 to 1400; detonating where they touch: the item's 10 aggravated dice and a blast within 256 units, `grenade_frag_emitter`, a shake); the brothers fight with their items by their models' own attack names; when they throw is OpenBL's ([scripting/melee.md](scripting/melee.md#npcs-throwing))
- [x] Damage: Blood Shield's `HealthBuffer` (half of each damage until spent, the shield ending with it), its view's overlay, the hits' `TraitEffect` blocks ([scripting/disciplines.md](scripting/disciplines.md#blood-shield)); effects drawn in the view take `Depth_offset` and draw over the world
- [ ] Damage: the Chang brothers' ghost, teleports and united attack; Blood Shield's body highlight and NPCs casting it
- [x] Filters and map logic: the six filter classes (triggers and buttons naming one, `TestActivator`), `logic_case`, `logic_pythoncheck`, `logic_npc_condition` ([scripting/triggers.md](scripting/triggers.md))
- [ ] Triggers: NPCs touching, `trigger_look`, the Bloodlines-specific ones (stealth, werewolf zones, discipline context)
- [x] Player: the jump as `rules.txt` and `vampire.dll` make it (BaseJumpVelocity 185, kept while the button is held for JumpHoldTime 0.2 s: 28 units tapped, 65 held), checked on footage
- [x] Player: water: the level by depth (wading steps of the water's material, no fall damage), swimming from the waist (along the view, up on jump, sinking idle, Source's water move with `vampire.dll`'s accelerate and friction) ([scripting/movement.md](scripting/movement.md#water))
- [x] Player: ladders: the ladder brushes (`CONTENTS_LADDER`, 40 maps) climbed as `vampire.dll`'s `LadderMove` has it (200 a second along the view's push turned up the face, 270 off on jump) ([scripting/movement.md](scripting/movement.md#ladders))
- [ ] Player: speeds measured against the original (provisional 190 run, 90 walk; the footage of the original's movement has no position readout and its camera turns, so a measurement wants a steadier capture); `rules.txt`'s Jumping `Vertical` and `Horizontal` tables by a "Jumping Feat" no shipped feat defines (the measured jump matches the base alone); static props and models as obstacles; the swim's own numbers; the water jump tried on a shipped shore (written to Source's rule); the ladder's footsteps
- [x] Third person, as `client.dll` does it: the camera on its 85-unit arm turned so the eyes and the aim point are 15° apart, looking between them, pulled in by walls, the player fading out within 32 to 18 units; the views blending over half a second; camera classes and `camera_prefs` (Z toggles while unarmed; viewer `--third-person`); the player's body (the clan template's model) idling, walking, running, crouching, jumping, falling and landing, its moving sequences at its ground speed; framing checked on footage of the tutorial ([CAMERA.md](CAMERA.md))
- [x] Melee, first part: the fists readied by the attack button (third person; Z holsters them), the attack picked for the movement keys held as `vampire.dll` picks it, combos in the attack's window, the swing's hit spheres tested against NPCs; viewer `--click` ([scripting/melee.md](scripting/melee.md))
- [x] Melee, second part: NPC sheets from `stattemplate`, the original's rolls (attack value, defence and soak rolls, `Melee_Reactions`), dodging and blocking by NPCs holding melee weapons, the damage, `OnDamaged` and `OnDeath` ([scripting/melee.md](scripting/melee.md#resolution))
- [x] Melee, third part: NPCs in the player's way; NPC knockbacks by the side struck (the hit records' slots), moved by their root motion; flying knockbacks thrown as hard as the attack value; blocks and dodges with the weapon held, and the player's recoil; a held fall for the dead ([scripting/melee.md](scripting/melee.md#reactions))
- [x] Melee, fourth part: NPCs with melee weapons fighting back (joining when struck or on sight, closing in, swinging their weapon's attacks on the same dice); the player's guard on TAB, blocks, dodges, knockbacks and knockdowns; NPCs warned as a swing begins ([scripting/melee.md](scripting/melee.md#npcs-fighting-back))
- [x] Melee, fifth part: NPCs with fists fight too; NPC paths by the `.ain` node graph (doors opened, NPCs stepped around) ([formats/ai_graphs.md](formats/ai_graphs.md#pathfinding)); dead NPCs drop their weapons, picked up with use ([scripting/melee.md](scripting/melee.md#dropped-weapons)); ragdolls for the dead ([scripting/melee.md](scripting/melee.md#ragdolls)); weapons in NPCs' hands ([scripting/melee.md](scripting/melee.md#weapons-in-hand)); prop entities solid ([formats/physics.md](formats/physics.md#static-props)); NPCs with guns shoot ([scripting/melee.md](scripting/melee.md#npcs-with-guns)); NPC makers spawn ([scripting/melee.md](scripting/melee.md#npc-makers)); the player's melee weapons from the F1 menu ([scripting/melee.md](scripting/melee.md#the-players-weapons)); the player's guns from the F2 menu, fired and reloaded ([scripting/melee.md](scripting/melee.md#the-players-guns))
- [x] Weapon menus: the layout from `CHudWeaponSelection`'s paint (1024×768 units: the emblem, the tiles 64 apart, the item frames with the one in use marked, the selection frame, the rounds; armour's taller tiles and frames, the player's clan's and sex's pictures) ([UI.md](UI.md#weapon-menus))
- [ ] Melee: NPCs' idles for holding weapons; ragdolls matched to the original's; hitboxes
- [ ] Third person: the camera's spring (`cdamp_*`), the seduction and death cameras, where the crosshair goes, the player's shadow, the armour's body, melee holstering on Z, how `vampire.dll` picks the player's activities
- [x] Static props solid: their `.phy` hulls (or model boxes) in the world's traces ([formats/physics.md](formats/physics.md#static-props))
- [ ] Physics: moving props, ragdolls and constraints (the `.phy` and lump 29 collision models)
- [x] Python scripting host: CPython 2.1.3 built as a 64-bit static library (32-bit ints on Windows, as in the original); modules imported through the game's file system; the original's start-up (`vampire`, `vamputil`, `G`) and per-map level scripts; entity outputs' statements run in `__main__`; `FindEntityByName`/`FindEntitiesByName`/`FindEntitiesByClass`/`FindPlayer`, `ScheduleTask`, `CreateEntityNoSpawn`/`CallEntitySpawn`; entity objects with their keyvalues as fields and inputs as methods. All 22 level scripts load; one session through all 101 maps ([scripting/README.md](scripting/README.md))
- [x] The player's character: every stat from `stats.txt` with base and current values, built from a clan template (`--clan`, `--female`) as the original builds one (checked against a tutorial save), money, quests (state awards from the experience table, paid once), inventory, ammunition; the character inputs (`MoneyAdd`, `ChangeMasqueradeLevel`, `HumanityAdd`, `Bloodgain`, `AwardExperience`, …); in Python the stats as the original's keyvalue fields (`pc.clan`, `pc.base_animalism`) and `SetQuest`, `GetQuestState`, `HasItem`, `GiveItem`, `RemoveItem`, `IsMale`, `CurrentMoney`, `GetMasqueradeLevel`, `GiveAmmo`, `AmmoCount`. Statements that raise in the first 30 s of all maps: 26 → 4 ([scripting/characters.md](scripting/characters.md))
- [ ] Characters: feats, the other character methods (`CalcFeat`, `SetDisposition`, `React`, …)
- [x] Travel: the cab's and the sewers' maps (the destinations the story opens), the loading screen and its tips ([scripting/travel.md](scripting/travel.md))
- [ ] Python: `SetOrigin`/`SetAngles`/`SetModel`, `npc` and `pc` for dialogue
- [x] UI drawing: screen-space images of the game's UI materials, fills, and text in its bitmap fonts, named as the UI scheme names them and sized for the screen as the original picks ([UI.md](UI.md))
- [x] HUD: health and blood bars in their frames with their emblems, placed by overlaying footage of the original (within a pixel or two); the crosshair and the use cursor over usable things; script output and events as fading message lines
- [x] HUD: the sneak gauge and its threat orb (`VStealth`; [UI.md](UI.md))
- [x] HUD: the infobar messages' two kinds: the lines' colours by type, the centred notices with their icons ([UI.md](UI.md))
- [x] HUD: the weapon in hand in the health emblem (the fists, melee weapons, the readied gun with its rounds), the discipline's orb in the blood emblem ([UI.md](UI.md))
- [x] HUD: the ammo counts' font and colour from the ammo display's paint (`Copperplate`, (204, 204, 153)); `Copperplate`'s size and letter spacing checked against footage of the discipline's name ([UI.md](UI.md#the-readied-gun))
- [x] Dialogue: conversations run as the original runs them (starting conditions, reply blocks up to the first empty row, `Trait N`/`Trait -N` conditions, NPC-line statements, actions, links and scripted links, auto-end and auto-link, female and Malkavian text, `npc`/`pc` in scripts, `times_talked`); the original's dialogue box measured from footage (panel, frame, fill, fonts, colours, spacing; text matches letter for letter); use talks to NPCs; number keys pick, the left mouse button shows the NPC's line. The Santa Monica diner's two conversations match footage of the original line for line ([formats/dialogue.md](formats/dialogue.md), [UI.md](UI.md#dialogue))
- [x] Sound output (`audio::Mixer`, SDL3 streams); dialogue voice lines (`line<N>_col_<e|f|m|n>.mp3`, the female and Malkavian recordings where they exist), replies after the voice, the last pick dimmed meanwhile, a number key interrupting, auto-end and auto-link lines continuing when said; checked against the original's speaking state
- [x] Dialogue camera: camera shots (`vdata/camerashots`, every file read), the NPC's `default_camera` shot or one a line asks for (`pc.SetCamera`), flown to from the player's eyes and back, looking at the head bone; NPCs turn to the player; the killer's close-up matches footage of the original ([formats/camera_shots.md](formats/camera_shots.md))
- [x] Conversation fades, measured on footage: the HUD out over 2 s and back, the box in and out over 0.8 s
- [x] HUD: the area icon (`worldspawn` `safearea`: combat, Masquerade, Elysium, as the client's table maps it) and the selected discipline's orb and power name, placed from footage
- [x] Character screen (C, L): Sheet, Info and Quest Log tabs from the original's art, laid out as footage shows it, with the help of the stat under the mouse ([UI.md](UI.md#character-sheet))
- [x] Inventory (I): categories, tiles and the selected item's panel from the original's art, laid out as footage shows it ([UI.md](UI.md#inventory))
- [x] Barter (`npc.StartBarter`): the vendor's stock by story stage and vendor state, prices with Haggle, buying and selling ([UI.md](UI.md#barter))
- [ ] Inventory: the info model in the panel, weapons' figures, equipping and dropping
- [x] Main menu: the turning skybox, the glow under the mouse, the title and buttons as `CVMainMenu` lays them out; Escape opens it over a game ([UI.md](UI.md#main-menu))
- [x] Load menu: the saves with their name, map title, play time and date, loaded from the list ([UI.md](UI.md#load-game))
- [x] Options menu: the six pages as the original lays them out; the mouse, volume and subtitles applied ([UI.md](UI.md#options))
- [x] Saving: OpenBL's own saves (every visited map's entities, the player and character, `G`, the event queue), quick save and quick load on F9 and F12 ([formats/openbl_saves.md](formats/openbl_saves.md), [ARCHITECTURE.md](ARCHITECTURE.md) decision 8)
- [x] Menus: the save dialog (new saves named as typed, overwriting, deleting), OpenBL's saves in the load menu, the confirmations ([UI.md](UI.md#save-game))
- [ ] Menus: saving the options, applying the rest of them, setting keys
- [x] Character creation: the wizard's questions, clan pick and help as the original runs `charcreatewizard.txt`, its points spent as the clan's CharGen template says, the sheet's creation mode (Base and Sheet tabs, name, Reset Stats, Accept, Cancel); New Game starts the tutorial with the character made ([UI.md](UI.md#character-creation), [characters.md](scripting/characters.md#creation))
- [x] Character screen: spending experience at the original's costs (`client.dll`'s `CVStatCost_t`: from the base rating, `New` from nothing for abilities and disciplines), Accept and Cancel; experience awards paid in the table's hundredths, as `vampire.dll` pays them ([characters.md](scripting/characters.md#experience), [UI.md](UI.md#spending-experience))
- [x] AutoLevel: the sheet's switch applied on Accept (`vautolvl` with the clan's `Default_AutoLevel_Template`, or -1), experience spent in the template's order at once and at each map entered ([characters.md](scripting/characters.md#autolevel))
- [x] Character screen: the quest log's boxes scroll with their buttons
- [ ] Character screen: the player's model (also on creation's Base tab)
- [x] Disciplines: using the self powers as `stats.txt`'s active discipline stats run them (blood, every IncPredependency, Initial and Add durations, renewing), their trait effects on stats, feats and items while they last, ending them; the selected discipline, the HUD's status line and time bars (from `client.dll`'s table, checked on footage), saved with the game ([scripting/disciplines.md](scripting/disciplines.md))
- [x] Feeding (F held): the victim in front as `vampire.dll` finds it, the attempt (NoBiting, sated, Ventrue blue bloods, bad blood; resisted with Hacking against Close_Combat_Brawl only in a fight), the pulses speeding up, blood and healing, the victim's health falling with its blood until it dies; the paired embrace from behind or in front, tall or short, on one origin; its sounds ([scripting/feeding.md](scripting/feeding.md))
- [x] Feeding camera: circling up from the eyes as `client.dll`'s `camfeed_` ConVars move it, eased in and out ([scripting/feeding.md](scripting/feeding.md#the-feeding-camera))
- [x] Feeding: the phases as `vampire.dll`'s grapple update changes them (the release after the loop's round; a plain release when let go during the grab)
- [x] Feeding: the thrown-off release (`RELEASE_PC_FLYBACK` when the victim's back is to a wall, the player landing where the body does), rat feeding (the cone search, the `ACT_RAT_FEED_` embrace, the Nosferatu's three points and the Ventrue's none), the histories' feed bonus and penalty gated by sex and tramps, the clans' trait effects at creation ([scripting/feeding.md](scripting/feeding.md))
- [x] Feeding: Humanity for killing an innocent (any kill by the player's hand; `HumanityAdd`'s doubling and clamps), the cowering victim's roll skipped ([scripting/reactions.md](scripting/reactions.md#humanity))
- [x] Feeding: a victim held by a power (entranced, mesmerized) does not resist, as the original's mesmerized, disoriented and lost
- [x] Disciplines' particles on the body and in the view (Fortitude's and Protean's views)
- [x] Potence: Strength per level, its glow on the body, its blows' and killing blows' effects, sounds, flash of light and screen shake
- [x] Dynamic lights (`te->DynamicLight`) on the world, props and characters
- [x] Celerity: the world slowed and the player not, its motion blur, others' bullets slow enough to see and dodge from level 3
- [x] Obfuscate's look: the body seen through, its overlay
- [x] Auspex: auras within its radius (moods from NPCs' AI not yet), Protean's heat; the casting effects of Auspex and Potence
- [x] NPC perception: noises and how far they carry (`sound_volume_table.txt`), the player's stealth in the dark (`stealth.txt`), NPCs' eyes and ears by Inspection, Obfuscate's cover and who sees through it; haters fight on sight and turn to noises ([scripting/perception.md](scripting/perception.md))
- [x] Stealth kills: the deaf zone behind NPCs (`stealthkillrules.txt`: the arc by Sneaking, the depth by hearing), who may be killed (sneaking with a melee weapon, an unaware NPC, from inside the arc within 95 units), the paired move by weapon on one origin, the victim killed as it ends, the cinematic shot between its events, the HUD's icon; NPCs deaf to the player sneaking in the zone ([scripting/stealth_kills.md](scripting/stealth_kills.md))
- [x] NPC reactions: the player's criminal and supernatural acts (weapons' CriminalLevel, kills, feeding, lockpicking, Protean, Celerity, activity zones) seen against NPCs' pl_* keys; pedestrians fleeing and cowering, cops suspecting and attacking, investigating, turning to noises; Masquerade violations with their grace; `SetRelationship` ([scripting/reactions.md](scripting/reactions.md))
- [x] NPC reactions: noises by class, whose an NPC looks into by its investigate_mode, the alert level rising from a turn to a step to a walk with the look-around and the lines, guns heard run to, looking around by chance, no_alert_state and full_investigate ([scripting/reactions.md](scripting/reactions.md#noises))
- [x] Cops: crimes witnessed reported to the player, the response after 5–7.5 s under the 30 s grace (a cop fewer than the level), the CopGenerator maker's cops sent to the scene or a wait area's OnCopsOutside/OnCopsComing, the pursuit mode's outputs and the 40 s heightened alert; the events_world entity and its inputs ([scripting/reactions.md](scripting/reactions.md#cops))
- [x] NPC reactions: the HUD's sneak icon and light gauge ([UI.md](UI.md))
- [x] NPC reactions: the hunt after the player is lost from sight (to where they were last known, looking about and waiting there, given up after a minute; [scripting/melee.md](scripting/melee.md#npcs-fighting-back))
- [x] NPC reactions: the hunters' pursuit mode's outputs ([scripting/reactions.md](scripting/reactions.md#cops))
- [x] NPC reactions: the static acts (bodies fled and reported by NPCs that see them, Protean's transformation seen from its place; [scripting/reactions.md](scripting/reactions.md#who-sees-them))
- [x] NPC reactions: `TASK_SUPERNATURAL_ACT` on the victims of Purge and Suicide (a static act of 2 where they stand); Blood Boil's waits for its schedule. The vehicle ignore timers are not applicable: no shipped map has a vehicle entity ([scripting/reactions.md](scripting/reactions.md))
- [x] Animation events: the sequences' events collected as characters cross them (`CharacterRenderer::take_anim_events`); the particle emitters (5111-5120: stealth kills' blood, cigarettes, Animalism), the ornaments in hand (4100-4102: cigarettes, bottles, cellphones, cards), the interesting-place sounds (4150-4154) ([formats/models.md](formats/models.md#animation))
- [x] Animation events: guns' muzzle flashes and smoke at the weapon's attachment, by the item's emitters (5001-5023)
- [ ] Animation events: shells and reloads (6001-6014), physics chains (2070, 2071), targeted discipline triggers (4020), monsters' outputs (1003)
- [x] Locks and keys: door knobs, padlocks and locked containers picked with lockpicks over (5 − Lockpicking / 4) / Celerity seconds, Lockpicking against their difficulty; keys open them (and may be used up); the lockpick bar, the infobar texts ([scripting/locks.md](scripting/locks.md))
- [x] Computers: terminals (`vdata/HackTerminals/*.txt`): menus, commands and their triggers, email, passwords, hacking with the Hacking feat ([scripting/computers.md](scripting/computers.md))
- [x] Keypads (`prop_keypad`): their titles, passcodes, `OnCorrectPassword`/`OnIncorrectPassword`, hacking ([scripting/computers.md](scripting/computers.md#keypads))
- [x] Containers: what they hold, their locks, the loot screen (Take, Give), `SpawnItemInContainer` and `DeleteItems`; money picked up as cash ([scripting/containers.md](scripting/containers.md))
- [x] Bodies: a dead NPC looted for the weapons it kept (`cantdropweapons`, `alternateequipment`) and its items, the Lootable icon over it ([scripting/containers.md](scripting/containers.md#bodies))
- [x] Saves keep NPCs' sheets: the dead stay dead, with their bodies' loot
- [ ] Bodies: guns' ammo looted, carrying bodies (no shipped `func_breakable` spawns anything: there are no breakable containers to build)
- [ ] Containers: lids opening, breaking them, looting bodies
- [ ] Computers and keypads drawn on their monitors; terminal state kept between uses and in saves
- [x] Targeted disciplines, the data: `disciplinetgt_000` to `_004.txt` read (thirty powers: range and spread, the filters and chance tables by the target's kind and stratum, the hit tables with their inheritance, the caster's and target's particles and sounds, projectiles) ([scripting/disciplines.md](scripting/disciplines.md#powers-aimed-at-others))
- [x] Targeted disciplines, the sim's use: the aim along the view, the filters and the hit picked by the tables (kind, stratum, chance), the blood and recovery, the hit's damage, effect and duration, ended by time or a blow (`sim::DisciplineHits`)
- [x] Targeted disciplines, the game's part: the right button casts at the character in view, the aim's highlight, the cast and hit particles and sounds, the victims' schedules as NPC states (trance and mesmerize, hysteria, purge with its act, the blood shot's knockback, afraid, berserk, the deaths) and the disoriented end ([scripting/disciplines.md](scripting/disciplines.md#powers-aimed-at-others))
- [x] Targeted disciplines, projectiles: a power's bolt flies to its target and lands on arrival; a hit's end casts back (the blood shot's return brings two blood) ([scripting/disciplines.md](scripting/disciplines.md#powers-aimed-at-others))
- [x] Targeted disciplines, the remaining schedules as chains: the ravens, the wolf, the bats' communion, the pestilence, Blood Boil's death and blasts, the beetle's knockback, Brainwipe's forgetting, Possession and Mass Hallucination as holds ([scripting/disciplines.md](scripting/disciplines.md#powers-aimed-at-others))
- [ ] Targeted disciplines, the rest: the summons' copied props (ravens, wolf, bats), Possession's following, the pestilence's burning and dropped weapons, Blood Boil's gibs; the bolt's model and a projectile stopped on the way; the victims' expressions and gestures; the `Count` caps and friends; which level a targeted power is cast at (OpenBL casts the rating's; the original's wheel walks the disciplines, not their levels: the HUD's discipline bucket lists the disciplines the character has, `client.dll` `0x100a94d0`)
- [x] Disciplines: the bucket shown while the wheel turns (the clan's emblem, a tile per discipline with its F1 to F7 label, the selected and the active marked, for 5 seconds) ([UI.md](UI.md#the-hud))
- [ ] Disciplines: what the effects do (Celerity's motion trail and bullet models, NPCs' moods for Auspex), sounds, hotkeys (the bucket's F1 to F7 are unbound by default), the `<Discipline>_Targeting` stats' part in which level a targeted power casts
- [x] HUD: `SetSafeArea`'s area icon, the stealth meter, the infobar icons
- [x] Sound, first part: the mixer in software (pitch, loops, panning, pausing), sounds kept by the server and played by the client, Source's fall-off and panning from `engine.dll`; sound schemes as `vampire.dll` runs them (music, combat and alert music fading by the mood, the ambient loop, random sounds around the player, FadeIn and FadeOut); `ambient_generic` (loops, one-shots, fades, volume, sources); WAV loop points ([AUDIO.md](AUDIO.md))
- [x] Sound, effects: the player's footsteps by surface as `vampire.dll` times them (`surfaceproperties.txt`, `$surfaceprop`); weapons by their items' `SoundData` (player and NPCs); impacts by `impact_snd_group` and soak, norm or crit; the folder schemes (`sndscheme_*.txt`) for doors, switches and NPC voices (pain, death); pickups; the infobar's sounds ([AUDIO.md](AUDIO.md#effects))
- [x] Sound: NPC footsteps on their animations' events, disciplines' activate, maintain and deactivate sounds ([AUDIO.md](AUDIO.md#effects))
- [ ] Sound, waiting for their gameplay: physics impacts and scrapes, computers, stealth kills, targeted disciplines, ejected shells; also NPC barks and idles, the original's levels for effect sounds
- [x] Sound: the combat music while cops or hunters chase the player, the alert music through the heightened alert after ([AUDIO.md](AUDIO.md))
- [ ] Sound: room effects (`RoomDSP`, dry), occlusion, ducking under speech
- [x] Dialogue camera as the original runs it: live points (frozen only under a None start), offsets to the left and in world axes for None, moving from rest and braking, each angle turning within `MaxTurnRate`/`TurnAccel` or in step with the move (`SyncRotateOnMove`), the hold zones (`DistanceTolerance`, `AngularTolerance`), the field of view taken at once, `AutoPositionFromTarget`, `SnapOnShotChange`, `DialogPOV` (the NPC looks into the camera), attachments, the DLLs' defaults; a cut back to the eyes when a conversation ends ([formats/camera_shots.md](formats/camera_shots.md#conversations))
- [ ] Dialogue camera: named entities, `ShowHud`, `DrawViewmodel`; NPCs on the floor where the original drops them (Doris stands 9 units above it)
- [x] Lip-sync, as the original's client does it: phonemes of the voice's `.lip` blended over the model's phoneme filter window, through the default and the character's own phoneme sets, onto its flex controllers in step with the voice; eyelids from the eyeballs' lid heights; blinking every 2.5 to 6 s with the client's 0.3 s curve ([ANIMATION.md](ANIMATION.md#lip-sync))
- [x] Faces in conversation: the disposition's resting and talking expressions (`npc.SetDisposition`, `dispositiontable.txt` with its Neutral and CopyDataFrom inheritance), loud expressions on the voice's `loud` stretches, lip-sync on top ([ANIMATION.md](ANIMATION.md#faces))
- [x] Conversation bodies as vampire.dll plays them: the disposition's stances (`stance_<name>_idle_1..3`, picked again at each loop's end), changes on the line's pauses and while waiting for the reply, fidgets, transitions on `npc.SetDisposition`, the lines' `sequence` events, and their `gesture` events layered over the stance, stretched to the event with eased blends; the NPC turning to the player at 450 degrees a second ([ANIMATION.md](ANIMATION.md#conversation-stances))
- [x] Faces as vampire.dll keeps them: the lines' `.vcd` expression events along their ramps (normalised Catmull-Rom), whole-face blending with the disposition's expression filling the weight left, loud expressions at full strength with smoothstep fades, the shared `expressions.vfe` for names a character lacks; Lacroix's first line matches the DLL's arithmetic ([ANIMATION.md](ANIMATION.md#faces))
- [x] Talkers' hooks: `WillTalk`, `OnDialogBegin` and `OnDialogEnd` (245 connections, 115 of them story functions), NPC-started conversations (`StartPlayerDialog` and its forms), `SetDontFacePlayerInDialog`, `SetDefaultDialogCamera`, `pc.RemoveCamera`; conditions combined with `|` and `&` and statements joined with `&` as the original splits them, curly quotes in scripts, `OneOfSet`, `CalcFeat`, `BumpStat` ([formats/dialogue.md](formats/dialogue.md#talkers-inputs-and-outputs))
- [x] Idle NPCs in their dispositions' stances (`SCHED_TROIKA_IDLE_DISPOSITION`): the classes that run it, the original's double pick outside conversations (a stance change every 7.4 s), the look-around roll every 5 s; one clock for the NPCs' systems, ticking through conversations ([ANIMATION.md](ANIMATION.md#stances-outside-conversations))
- [ ] Interesting places (`intersting_place`, 1,242 in 58 maps; 730 NPCs with `use_interesting`: Doris at her register, Jack leaning on his wall, the dancers), which those NPCs walk between and act at
- [ ] Dialogue: NPCs walking up to start a conversation, `PlayDialogFile`, `SeductiveFeed`, `IsFollowerOf`, `HasWeaponEquipped`, `Whisper`; eyes outside conversations; faces of NPCs not talked to, dialogue disciplines (`DialogDiscipline`, `SeductiveFeed`), replies fading in (no mouse selection: the original picks replies by number only)
- [ ] UI screens: inventory, character sheet, journal, menus
- [ ] Input bindings, audio

## Phase 3: single-player parity

- [ ] Character creation through to every ending
- [x] Load original saves, first part: the map, the player's position, view and character sheet, the scripts' `G` (`--load SAVE`; [formats/saves.md](formats/saves.md#loading-a-save))
- [x] Load original saves, second part: the map's entities aligned with the save's class by class (names, hidden, removed, doors where they were, triggers, relays and timers disabled); checked over the Unofficial Patch's maps the test saves were made on
- [x] Load original saves: the player's items (the entities it owns)
- [x] Load original saves: props, NPCs and other moving entities where the save has them
- [x] Load original saves: money (`m_iMoney`) and the journal's quests (`m_QuestList`); 14 saves of the unpatched game load over the Steam maps
- [x] Load original saves: quests at their saved states (`idxState`), the guns' magazines (spare rounds written, untried), the entities made while playing made again (loose items, makers' NPCs, physics props), the event queue, and the other maps the save holds as level changes enter them ([formats/saves.md](formats/saves.md#loading-a-save))
- [ ] Load original saves: other classes' own state (buttons, counters, NPCs' sequences, the dead), the journal's order
- [x] Mods: the Unofficial Patch's re-encoded textures (the range table trusted only at its end, the cubemaps' resident count clamped; [formats/textures.md](formats/textures.md#tth-layout)), its Python (`import nt` finds a module that refuses the file system; packages and their relative imports for `zvtool`; [scripting/README.md](scripting/README.md#modules)); its character creation and the tutorial run over it
- [ ] Parity test suite passes for every map

## Phase 4: modding API

- [ ] Registries become stable, documented and versioned
- [ ] Mod loading: mounting, load order, conflict reporting
- [ ] Example mod that adds a new clan without overriding an existing one

## Phase 5: multiplayer

- [ ] Research the cut multiplayer content left in the game data
- [ ] Network replication on top of the Phase 2 client/server split
- [ ] Vampire and hunter factions with the cut hunter abilities, plus a human faction

## Phase 6: content tools

- [ ] Map, dialogue and asset pipelines for new content

## Parity testing

To prove "1:1", we need repeatable comparisons with the original game:

- **Format round-trips**: read and re-write every file in the install, and check the result byte for byte.
- **Visual**: compare captures of fixed camera positions in each map, original against OpenBL.
- **Logic**: trace script, dialogue and quest state from scripted playthroughs and diff the traces.
- **Saves**: load original saves, and check that saves written by OpenBL load in the original game where the formats allow it.
