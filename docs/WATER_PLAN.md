# Water plan (2026-12-30; kept for later, nothing started)

What could make the water better than [Enhanced Water](RENDERING.md#enhanced-water) has it today, chosen from current games' techniques by what the maps hold. All of it OpenBL's own. The [visual plan's rules](VISUAL_PLAN.md#rules-every-item-follows) apply to every item: options, on/off pairs, measured cost, no light where there is none.

## What the maps hold

Some twenty of the game's maps have water, and nearly all of it is one of these (leaf water and faces, read from the map files):

- **Shallow channels**, 20 units deep: the sewers under all four hubs, parts of the Warrens, Prelude II's hub.
- **Flooded rooms and shafts**, 60 to 1100 units deep: the Warrens, the Plaguebearer's sewer, Prelude II's sewer. The only places to swim in for long.
- **Clear lit pools:** the Giovanni mansion, `ch_temple_2`, the Vesuvius, the Lotus.
- **Ponds and a cave lake:** `ch_temple_1`, `sp_giovanni_1`, `sp_soc_3`.
- **Open sea**, looked at from the shore: `sm_pier_1`, and `la_dane_1`'s in its 3D skybox.

So what counts is water seen from close by, indoors, by lamplight, with people in it; the open ocean matters in two places.

## What is missing today

Seen in captures at the played settings (`la_hub_1`, `hw_warrens_5`, `la_plaguebearer_sewer_1`, `sp_giovanni_2a`, `sp_soc_3`, `ch_temple_1`):

1. The surface does not know anyone is there. Splashes are drawn over it, but no wave leaves a wading body, a bullet, a falling crate or a trickle from a pipe.
2. The Giovanni pool has eight lamps in its walls and a tiled floor with no pattern of light on it, nor on the walls round it.
3. In the Warrens and the Plaguebearer's sewer the water between the reflections is plain black: a lamp lights nothing inside the water.
4. Every channel's waves drift the same way, 45 degrees to the map, across the channel as often as along it.
5. Walls and pillars meet the water in a clean line, dry down to it.
6. From below, the surface lets everything through at every angle, and the water has no body: no shafts of light, nothing afloat.
7. Strong lamps make hard white patches; one pair of pictures serves one height of water.

## Items

Sizes: S a few hours' round, M a round of its own, L several.

**W1. Ripples from what touches the water (M to L).** A grid of heights about the player, stepped as waves on the graphics card: the four neighbours' heights, damped, turned back at walls. Wading and swimming bodies, bullets, thrown and falling things, drips, rain and splashes push it; its slopes are added to the waves' normals, so reflection and refraction bend with it. The grid follows the player and sleeps while still. *After:* Müller-Fischer's height fields and Tessendorf's iWave; wave particles (Yuksel) are the alternative where the grid would be too coarse. *Risk:* a wave must not pass through walls or between channels side by side, so the water's outline goes into the grid.

**W2. Caustics (M).** The dancing web of light on pool floors and submerged walls, and its reflection on walls and ceilings over lit water. Made from the water's own waves: a mesh of light rays bent by the surface, each patch brighter by as much as it shrank (Wallace), kept as a small tiling picture, and with W1 a second one about the player, so a wader's rings run over the floor. It scales the light a lamp gives there and adds nothing in the dark. *Risk:* taste; strength by depth and murk, so that sewers get a hint and pools the whole effect.

**W3. Water with a body (M).** Light is taken away by depth, red first, and lamps light the water itself, in place of one flat fog colour (absorption and scattering, as in Unreal's single layer water). The map's own fog colour and distance set the tint and the murk, so a sewer stays a sewer. The lamps' shadow maps can cut shafts into it. *Risk:* mood. The Warrens are meant to be dark: on/off pairs first, off until the owner has seen them.

**W4. Currents (M).** Waves, dirt and foam move along the channel, round pillars, faster where it narrows: two copies of the waves carried along a map of directions, each reset while the other covers it, with noise against the pulse (Valve, Left 4 Dead 2 and Portal 2). The directions come from the maps' push volumes where there are any (`hw_warrens_1` to `_3`, `bp_sewer_1`); elsewhere they have to be worked out from the channel's shape, and still pools stay still. *Risk:* the hub sewers have no push volumes, so which end is downstream is OpenBL's guess.

**W5. Where water meets things (S to M).** A dark wet band on walls and pillars over the waterline, a thin broken line of foam where the current or a ripple meets them, darker ground at a shore.

**W6. Under water (M, in parts).** From below, the world above shows only in a round window overhead (48.6 degrees from straight up) and the rest of the surface mirrors the pool; shafts of light under lamps, moving with the waves; specks afloat near the eye; a proper edge of water across the screen while the eye is half in; drops running off the view on coming out. *Risk:* the window hides what is above at a low angle, which the original shows: a taste question, and drains and exits must stay easy to find.

**W7. Better highlights and reflections (M).** Glints widened by the waves too small to see at that distance, so far water shimmers less and near lamps are not flat white patches; screen-space reflections, which the wet streets already have, for water at a second height.

**W8. Waves with a shape (L).** A real swell at the pier and in the cave: a fine mesh moved by a few summed waves, with foam on the crests. Two or three maps gain, so last.

## Left out

- **A full ocean spectrum in cascades (FFT)** and **Horizon's breaking waves:** made for coastlines and open sea; the pier's sea is a strip in the dark.
- **Ray traced water:** wants cards with it, and the mirrored views already show what is off the screen, which is what it would be for.
- **A real fluid simulation:** nothing in the maps fills, drains or pours by it.

## Order proposed

1. **W1**, since W2, W5 and W6 look better with it and nothing else changes how the water *feels*.
2. **W2**, the largest gain in lit pools for its size.
3. **W3**, with pairs for the owner before it is on by default.
4. W4 and W5 together, then W6, W7, and W8 if still wanted.

No costs are given: none of this has been built or measured. The budget is the visual plan's.

## Sources

- Alex Vlachos, *Water Flow in Portal 2*, SIGGRAPH 2010: <https://www.gamedevs.org/uploads/water-flow-in-portal2.pdf> (read)
- Hugh Malan, *Rendering Water in Horizon Forbidden West*, SIGGRAPH 2022: <https://advances.realtimerendering.com/s2022/SIGGRAPH2022-Advances-Water-Malan.pdf> (read)
- Epic, *Single Layer Water Shading Model*: <https://dev.epicgames.com/documentation/en-us/unreal-engine/single-layer-water-shading-model-in-unreal-engine> (a summary read)
- Evan Wallace, *Rendering Realtime Caustics in WebGL*: <https://medium.com/@evanwallace/rendering-realtime-caustics-in-webgl-2a99a29a0b2c>, by way of Maxime Heckel's account: <https://blog.maximeheckel.com/posts/caustics-in-webgl/> (a summary read)
- To read before the item they are for (known from search results only): Tessendorf, *Interactive Water Surfaces* <https://jtessen.people.clemson.edu/reports/papers_files/Interactive_Water_Surfaces.pdf>; Müller-Fischer, *Fast Water Simulation for Games Using Height Fields*, GDC 2008 <https://media.gdcvault.com/gdc08/slides/S6509i1.pdf>; Yuksel, *Wave Particles*, 2007 <https://www.cemyuksel.com/research/waveparticles/>; Monzon and others, *Real-Time Underwater Spectral Rendering*, 2024 <https://onlinelibrary.wiley.com/doi/10.1111/cgf.15009>
