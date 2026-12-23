# How the original renders

This page describes what the original game's pixel shaders do, in prose. The shaders ship with the retail game as DirectX 8 assembly in `materials/dxshaders/*.psh` (112 files), plus compiled `shaders/*.vcs` (plain shader bytecode with constant tables, one shader per combination). Reading them for this purpose is allowed by [LEGAL.md](LEGAL.md). Their code is never copied into this repository, and OpenBL's shaders are written independently.

The original works in **gamma space**: colours from textures are used as stored, multiplied together, and written to the screen with no linear conversion. OpenBL works in linear space, so each rule below is followed by its linear equivalent.

## World surfaces (`LightmappedGeneric`)

- **Lit colour** = base texture × vertex colour × lightmap × 2 × (overbright ÷ 2). The engine passes the overbright factor as a constant. With the usual overbright of 2, the last factor is 1, so the shader doubles base × lightmap.
- **Lightmap texels.** The lightmaps are stored as linear `ColorRGBExp32` luxels, and the engine converts them to an 8-bit texture before drawing. That conversion is inside the engine binary, so it has not been read, but it has been **measured**: texel = luxel^(1/2.2) ÷ 2.
  - Method: captures of the original compared with OpenBL renders of the same camera ([PARITY.md](PARITY.md)). Per 8×8 block of world surface, the original's gain (capture ÷ base texture) against OpenBL's summed luxels fits gain = 0.97–0.99 × luxel^(0.43–0.45) in every channel, on two captures.
  - The bump-mapped lightmap shader contains a commented-out "quadratic approximation to pow(x, 1/2.2)", which shows that the gamma conversion was moved out of the shader.
  - With the shader's doubling, the output in linear terms is **base × luxel** (scale 1.0). An earlier estimate, texel = (luxel ÷ 2)^(1/2.2), gave a scale of 2.297 and rendered the world 2.3× too bright.
- **Saturation.** An 8-bit texel cannot exceed 1, so the combined lightmap saturates at a linear value of 2^2.2 ≈ 4.59 (inferred from the texel formula, not yet seen in a capture). OpenBL clamps the summed light styles there.
- **Gamma 2.2.** The original's colour is pure gamma 2.2, and OpenBL uses the same curve, not sRGB. Textures, the window and render targets are plain 8-bit formats holding encoded values, so texture filtering also happens on encoded values, as on DX9 without sRGB reads. Shaders decode a texture's colour with x^2.2 where light multiplies it and encode the result with x^(1/2.2) (`to_linear`, `to_gamma` in `shaders/color.hlsli`). Sprites, particles, water's render targets and environment maps use the encoded values directly. With sRGB, the curve's linear toe made dark tones too dark: on `sp_tutorial_1` the view below the ceiling (mostly world) measured 0.89 / 0.84 / 0.71 of the original's encoded brightness, and 1.02 / 1.01 / 1.01 with gamma 2.2. In the `sm_hub_1` alley (station 4 in [PROXY_CAPTURE.md](PROXY_CAPTURE.md)), the road's blue went from 3.8 to 9.8 (the original: 8.0) and a wall's from 2.9 to 8.4 (17.6).
- **Blending in gamma space.** The original blends translucent surfaces, decals and particles on gamma-encoded values. OpenBL does the same: the window and render targets use plain 8-bit formats, every pixel shader encodes its output itself, and blending works on the encoded values. `DecalModulate` is exactly the original's 2 × texture × destination on encoded values.
- **Which faces are drawn.** A face is hidden by its texinfo flags (no-draw, sky, trigger, skip, hint), which vbsp sets from the material's `%compile*` keys, or by its brush entity's class: triggers, `func_dustmotes`, `func_particle` and `inspection_brush` never draw their brushes (760 faces of `trigger_hurt` have a plain texture). Nor do brushes of classes `vampire.dll` makes nothing of, which its `MapEntity_ParseAllEntities` skips ("Can't init %s"): `ent_angl`, a checkered box in `hw_609_1`'s basement, is neither drawn nor solid (`formats::game_class`; with it `ai_script_conditions` and `ambient_location`, which have no brushes). Other materials in `tools/` are ordinary surfaces: `tools/black` is the ceiling-fan rod in `sp_tutorial_1` and blacks out openings in 31 maps; `toolsblack`, `fade1` (a translucent fade, under the `sm_pier_1` pier) and `grid` (hidden behind bar shelving) also appear on world faces.
- **Self-illumination**: the result blends from the lit colour to base × self-illumination tint, by the base texture's alpha.
- **Detail textures** (`$detail`): multiplied in at 2× (a mid-grey detail texture leaves the colour unchanged), before the lightmap doubling. The DX8 shaders do the same on models (after lighting) and unlit surfaces, all on gamma-space values. In the shipped data only the `shadertest/` materials and the two cracked breakable-glass materials (`glass/breaksurf/break_glass_*_cracked`, `ShatteredGlass`) name a `$detail`; no map pakfile does. So only broken glass shows one, as its crack ([Broken glass](#broken-glass)); the rest matters for mods.

  OpenBL multiplies the encoded colour by 2 × the raw detail texel, after lighting and self-illumination and before the environment map, on the world, props and characters (`apply_detail` in `shaders/color.hlsli`). The detail coordinates are the untransformed base coordinates × `$detailscale`. Its default of 4 is from the Valve Developer Community's `$detail` page; the shader DLLs register the parameter, but its default is set in code, so it is not confirmed for this engine. Checked by mounting a scratch mod that gives 120 of `sp_tutorial_1`'s world materials `shadertest/detail` (mean texel 127.5): the walls gain its pattern and keep their brightness (ratio 1.02), and renders without a `$detail` are pixel-identical to before.
- **Environment maps** (`$envmap`). The DX8 `.psh` files have two orders: the older shaders add the envmap to the base before lighting, the `v2` ones after. At DX9 the game uses `lightmappedgeneric_ps20` (compiled), which adds it after lighting:
  - lit colour + envmap(R) × `$envmaptint`, with R the eye vector reflected about the vertex normal;
  - then `$envmapcontrast` lerps towards the colour squared, and `$envmapsaturation` lerps from its grey (mean of the channels);
  - an optional Fresnel term (`$fresnelreflection`) scales it;
  - everything on encoded values.

  The mask is `$envmapmask` (colour), 1 − base alpha with `$basealphaenvmapmask`, or the bump map's alpha with `$normalmapalphaenvmapmask`.

  Other parameters:
  - **`$fresnelreflection`** (help text in the shader DLL: "0.0 == no fresnel, 1.0 == full fresnel") is set by no shipped material. The default is no Fresnel, and the road brightness above confirms it: full Fresnel would remove almost all of the near road's reflection.
  - **`$envmapmode` and `$envmapcameraspace`** are registered only by `MaterialSystem.dll`, as generic material flags. No shader reads them, so OpenBL ignores them too.
  - **`$envmapsphere`** marks a 2D sphere map (a mirrored ball seen from the camera) instead of a cube. Only three real materials use it: `dev/dev_envmap` and the two breakable-glass shard materials. OpenBL resamples sphere maps into 32 × 32 cube maps at load time, as if seen looking along +x, so the shaders keep one lookup.

  **Cubemaps** are in each map's pakfile as `materials/maps/<map>/c<x>_<y>_<z>` (32 × 32, 7 faces, the 7th a sphere map) plus `cubemapdefault`. The map compiler writes per-cubemap `patch` copies of the materials that use one (`<material>_<x>_<y>_<z>.vmt`, inserting `$envmap`). Materials it left with `env_cubemap` get the default cubemap. Faces are in Source's world axis order, so a world-space reflection vector samples them directly, as a cube map.

  **Wet streets:** street materials drive `$envmaptint` with `GlobalWetness`, so they only shine in rain. The road outside the pawn shop on `sm_hub_1` is not one of them. Measured against the original (camera −1839.87 −2179.87 −40, pitch 9.22, yaw 325.05), its mean colour is 74 65 45 near and 94 82 57 further away. OpenBL gives 69 60 37 and 93 81 55 with environment maps, and 49 38 17 and 80 67 39 without.
- **Translucent lightmapped surfaces**: base × lightmap × 2, with alpha from the base texture.

### Marked luxels

The maps' lightmaps hold luxels that are no light at all: pure red, ten or twenty times full brightness (255 × 10 or × 20 in the lump's units: `159 0 0` at exponent 4 or 5; about 2,500 over all the maps have some real light added, so their red stands about 2,544 over the other colours). `sp_tutorial_1` has about 4,600 of them in 491 faces. They sit where the compiler had no place to take a sample, mostly a face's corner that runs into another brush: the end of a window sill, the foot of a pilaster.

- **What they looked like.** Drawn as light, each is a patch of saturated red a luxel wide, fading into the face: red corners under every window of the tutorial's alley.
- **The original shows none.** Footage of the same building (`1_Prologue part 1.mp4`, 336 s) has the sills dark like the wall about them. How its engine comes to that was not found: `engine.dll` holds no such constant, and the lightmap builder was not read to the end.
- **What OpenBL does** (`formats::repair_marked_luxels`, as a map is read): a marked luxel takes the mean of the luxels next to it that are not marked, a ring at a time where a patch is wider; a lightmap of nothing else is black. So do the lights sampled from lightmaps (props', characters'). `BspFile::repaired_luxels` counts them.

### Faces without a lightmap

Some faces have no lightmap in the file (no offset into the lighting, or no light style):

- **Faces that take no light** (`SURF_NOLIGHT`: water, unlit materials) are drawn at full brightness.
- **Faces that take light and were given none** are black. These are slivers the map's compiler left without samples, a few to a few hundred a map, mostly where a window sill or a wall's foot meets another brush. `engine.dll`'s lightmap builder (`0x2006f980`) fills a surface's lightmap with 0 before it adds the surface's samples (with 1 under a flag, read as the map having no lighting), so a surface with none stays dark. OpenBL drew them at full brightness before: small bright patches of the wall's own texture in a dark street. The viewer's map line counts them ("faces given no light").

A map with no lighting at all is drawn at full brightness throughout.

## Two-texture blends (`WorldVertexTransition`)

The blend factor is not a vertex attribute. It is stored in the **lightmap texture's alpha**, and the shader uses one minus it: the second base texture shows where that alpha is 0. The result is then lit like other world surfaces. OpenBL keeps the displacement alpha per vertex. That gives the same blend if the engine writes 1 − alpha/255 into the lightmap alpha, which is unverified.

## Bump-mapped lightmaps

Faces whose texinfo has `SURF_BUMPLIGHT` (0x800) store four lightmaps per style: the flat one, then one per basis direction in tangent space ([formats/maps.md](formats/maps.md)). 23,279 faces in 59 of the 101 maps have it, most in the Warrens, the Chinatown temple, the Santa Monica and Ash sewers. 19,560 faces over all maps have both the flag and a `LightmappedGeneric` material with a `$bumpmap`, mostly sewer, Warrens and temple walls.

The original's `lightmappedgeneric_ps20` (read from the shipped `.vcs`) lights those faces from the three directional lightmaps only:

- the normal is the bump map's texel × 2 − 1, not renormalised;
- each weight is the normal dotted with one basis direction, clamped at 0: (0.816497, 0, 0.57735), (−0.408248, 0.707107, 0.57735) and (−0.408248, −0.707107, 0.57735);
- light = (w₀ L₁ + w₁ L₂ + w₂ L₃) / (w₀ + w₁ + w₂), a weighted average;
- the vertex shader places the three lightmaps 1, 2 and 3 lightmap widths to the right of the flat one, and samples the bump map at the untransformed base coordinates (`$bumptransform` only appears on water-like materials).

**What the three textures hold** is not the file's directional luxels as they are. As the material system writes a bump-lit face's lightmaps (`MaterialSystem.dll` `0x1000a0d0`, in its lightmap update `0x10009b70`; Source's `LinearToBumpedLightmap`), with the styles already summed, for each luxel and colour channel:

- the goal is the flat luxel's encoded value (the table at `0x1005bfe8`, 4,096 entries indexed by the linear value × 1024: what a flat lightmap would hold);
- the three directional luxels are averaged (× 1/3, `0x10049c3c`), and each is multiplied by goal / average (0 where the average is 0);
- so the three always average the flat lightmap's value: the flat lightmap says how bright a point is, the directions only from where its light comes. A direction that comes out over the texture's 1.0 is then cut back, the three sorted by their brightest channel first (that part was read only as far as the sort).

OpenBL does this in the world shader, per pixel: the flat lightmap and each direction summed over the styles in linear terms, goal = flat^(1/2.2), each direction × goal / the three's mean, held at the texture's limit, then the shader's weighted average on those encoded values and back to linear. *OpenBL's:* a direction over the limit is simply held there, not shared out among the others.

Until 2026-12-13 OpenBL used the directional luxels as they are (each encoded by itself). Where they are sound that came out a little dark (the temple start view 17% darker than with flat lightmaps, a sewer wall 9%; over ch_temple_3's 2,402 bump-lit faces the three directions average 0.94 of the flat lightmap). Where they are not it was far off: `sm_warehouse_1`'s 56 bump-lit faces (the platform's planks, `wood/malkfloorb` and `c`, and the boxcars' `dev/dev_corrugatedmetal`) have one or two of the three directions thousands of times too bright, exponents of 6 to 12 where the flat luxels have -5 to -3 ([CONTENT_ISSUES.md](CONTENT_ISSUES.md)), and the platform and the boxcars were lit to saturation. Scaled to the flat lightmap they are as bright as it says, as in the original; only the bump map's relief on them is lit from the wrong sides. The same view with `--no-bump` now has the same mean brightness to 1% in both maps.

**Environment maps.** With a `$bumpmap`, the reflection is about the bumped normal, in world space:

- the vertex shader passes a tangent frame (tangent, binormal, normal), and the pixel shader takes n.x × tangent + n.y × binormal + n.z × normal;
- the tangent and binormal come from the engine. The map data shows they are the texinfo's u and v texture axes, made perpendicular to the face (+u, +v). With that frame, the three directional lightmaps agree with where the strongest light is for 76–80% of the bump faces on ch_temple_3, hw_warrens_1, hw_warrens_3 and hw_ash_sewer_1; the other sign choices score 21–65%;
- the mask is the normal map's alpha, in every combination: none samples an `$envmapmask`, so materials that name both (`metal/danewll*`, `stone/libcolumn*`) use the normal map's alpha, and so do the three without `$normalmapalphaenvmapmask` (`concrete/sewflra`, `concrete/zhaflra`, `objects/manholecovera`);
- the mask multiplies the cube map's colour before `$envmaptint` and `$envmapcontrast`, not after as for flat surfaces;
- some combinations add a Fresnel factor, (1 − n̂·ê)^5 scaled and offset by a constant the engine sets. No material sets `$fresnelreflection`, so OpenBL leaves it out.

This applies to the faces without directional lightmaps too: they are lit from the flat lightmap, but still reflect about the bumped normal.

**Two-texture blends.** `worldvertextransition_ps20` has no bump-mapped combinations, but `lightmappedgeneric_ps20` has combinations with a second base texture and a normal map. Only `WorldVertexTransition` materials have a second base texture, so its bump-mapped blends use these. The normal map then serves both layers, and the envmap mask is its alpha too. Combinations with a `$bumpmap2` blend the two normal maps by the same factor as the two base textures, but no shipped material has one. Five blends have a `$bumpmap` (`blends/warrtunnela`, `warrtrash`, `seablend`, `searock_tunnel`, `veslavarock`, on 8 maps). Their `$bumpbasetexture2withbumpmap` is 0 on two of them, yet no ps20 combination leaves the second layer unbumped, so OpenBL bumps both. On `sp_soc_3`'s tunnel walls, the result keeps more of the warm lantern light and less of the blue fill than the flat lightmap, as the three directions separate them.

Bump-mapped materials on faces without the flag use the flat lightmap, as there is nothing else. `VTMBRemastered_Viewer --no-bump` uses the flat lightmap and unbumped reflections (with the material's own envmap mask) everywhere, and vertex lighting on models.

## Models (`VertexLitGeneric`)

At DX9 the original draws models with `vertexlit_and_unlit_generic_vs20` and `_ps20` (read from the shipped `.vcs`: 1,408 vertex shader combinations, 8 static × 176 dynamic). The pixel shader multiplies the base texture by the interpolated lighting and `$color`, with no doubling and no clamp. The vertex shader lights each vertex with the sum of:

- **an ambient cube**: six colours, weighted by the squared components of the world-space normal, the sign of each component picking the + or − face;
- **up to two lights**, each directional, point or spot (the dynamic combinations cover none, one or two of any kind). Each gives colour × max(n·l, 0). Point and spot lights are also multiplied by 1 / (constant + linear × d + quadratic × d²) and by saturate(1 − d² × w), with w a per-light constant. Spot lights add saturate((cos − outer cosine) × scale)^exponent;
- **a baked per-vertex colour** (a second colour stream), in some combinations: multiplied by the overbright factor, then raised to the power 2.2. This is the per-vertex lighting the engine bakes for static props (its console has `r_staticlighting 1`). Combinations exist with it alone and with it plus the cube and lights.

**Half-Lambert.** A static combination replaces max(n·l, 0) with (n·l × 0.5 + 0.5)². The `$halflambert` material flag selects it, and no shipped material sets that flag (0 of 11,049), so the original lights models with plain Lambert. The bump-mapped shader has the same switch.

The engine computes what it passes in. How it builds a model's lighting, and the baked colours, was read from `engine.dll` and `StudioRender.dll` (below); w, the range term of the shader path, is still unknown.

**Units.** The vertex shader treats light as linear (it raises the baked colours to 2.2), and the pixel shader multiplies it straight onto gamma-space texels. Yet in two captures of `sp_tutorial_1`, each prop's brightness in the original (divided by its base texture) follows OpenBL's light level with a slope well below 2.2 (0.88–1.06 per channel measured through the sRGB curve with the earlier indirect weight of 0.5; 1.2–1.4 in gamma-2.2 terms, which the lower weight below accounts for). So the screen colour is base × light in OpenBL's linear terms, as for the world (scale 1.0), and the engine must pass gamma-encoded colours. OpenBL evaluates the shader's formula in linear terms.

**The original's lighting state.** Read from `engine.dll` (black-box; what it does, not how it is written). For each model the engine keeps a lighting state sampled at one point: for static props the lighting origin from the map's static-prop lump when the prop sets one (flag bit 2), otherwise the model header's illumination point (the vector at 0xa8, which in the shipped models is the centre of their bounds) moved into the world by the prop's origin and angles. The state has an ambient cube and up to `r_worldlights` local lights (default 2; the defaults of `r_radiosity` 2 and `r_worldlightmin` 1/128 below are also from the binary, and no shipped config changes them):

- **Indirect light** (`r_radiosity` 2): 162 rays from the point, 57,016 units long, each to the first surface it meets. A ray that meets a sky face takes the intensity of the map's `light_environment` ambient light; any other surface gives the light in its lightmap at the hit (the luxel at the truncated lightmap coordinates, all its styles summed at their current brightness) times the reflectivity of that surface's material. A material's reflectivity is the VTF header's reflectivity of its first texture among `$basetexture`, `$envmapmask`, `$bumpmap`, `$dudvmap` and `$normalmap` (the same values vbsp stores per texdata). Each cube face is the average of the rays on its side, weighted by the cosine to the face's axis.
- **World lights**: every type except the sky ambient. A light is considered if its cluster is in the point's PVS, its attenuation at the point is above zero (point and spot: 1 / (constant + linear × d + quadratic × d²), cut off beyond the radius when there is one; emissive surfaces: 1 / d² with d² at least 1, also cut at the radius), its brightest channel times that attenuation is above `r_worldlightmin`, and a trace from the point towards it, stopping 8 units short of the light, is clear. The sun counts once, with factor 1, where a ray against its direction meets the sky.
- **Light styles**: the state is built in two parts. Lights of style 0 are taken at full brightness when the state is first needed. Lights with any other style are listed when the state is created (those whose cluster is in the point's PVS) and added on top of the cached style-0 part through the same selection, at their style's current brightness (the style's value over 264, 'm' being 1); the state remembers which styles it depends on and redoes that styled part when one of them changes (the style-0 part and the indirect light are kept). So a flickering or switched light changes which lights are local and what the cube holds, as it changes the lightmaps.
- **Choosing the local lights**: each considered light gets a brightness, the luminance of its intensity times its attenuation, without the spot cone. Lights at least `r_worldlightmin` bright fill the local-light slots; when the slots are full, a brighter light replaces the dimmest one, so the brightest two are kept. Every light not kept goes into the cube, spread over the faces by the cosine to each axis and multiplied by its spot cone (or, for emissive surfaces, by the cosine at the emitter). The sun goes into the cube with no direction, so it adds nothing there: it lights a model only as a local light.
- **Local lights** are passed on as: point lights with their three attenuation terms; spot lights with the outer cone kept between 80 degrees and 0.99 in cosine and the inner cone at least 0.001 tighter, and the spot exponent (0 meaning 1); emissive surfaces as spot lights along their normal with an 80-degree cone, a linear falloff and 1 / d² attenuation; the sun as a directional light. Each also gets a range: its radius, or, without one, the distance at which the length of its intensity over its attenuation falls to 0.03.

**The static-prop bake** (`CModelRender::UpdateStaticPropColorData`, run when the map loads, behind `r_staticlighting`, default 1): for every vertex of every static prop, the engine takes that prop's lighting state with its style-0 part only and evaluates `StudioRender`'s lighting function at the vertex's world position and normal: the cube weighted by the squared normal components, plus each local light's colour × max(n·l, 0) × its attenuation × its spot ramp, with nothing beyond the light's range and no visibility test per vertex. The sum goes through the gamma table (index = light × 1024, entry (i / 1024)^(1/2.2) × ½ for overbright 2, at most 1), is clamped to 0–1 per channel and stored as an 8-bit vertex colour. The shader's baked-colour combination would undo the encoding (× 2, then ^2.2). **The bake is not drawn in this build**, though: static props are drawn like other models (`CStaticProp::DrawModel` hands its light cache to `CModelRender::DrawModel`, which calls `RenderModel`), and `RenderModel` always asks for the whole lighting state (style-0 lights, styled lights and dynamic lights) and passes no colour meshes to `StudioRender` (the field of its draw info that `StudioRender` hands down as each mesh's colour stream is always null). So static props are lit by the shader from the same state as every other model, styled lights included.

**OpenBL's model** follows that state: one sample per model at its lighting origin (props: the static prop's lighting origin, else the model's centre; NPCs: chest height), the same indirect gather with each hit surface's texdata reflectivity, the same choice of local lights, and the cube for the rest. The two local lights are evaluated per vertex in the shader (per pixel with a normal map), with the same ramps and cones and a hard cut-off at the range. Lights with a style take part at the style's current brightness: each model keeps the lights it gathered when the map loaded, without their styles applied, and chooses its local lights and cube again whenever one of its styles changes value (`PropRenderer::update_lighting`, `CharacterRenderer::update_lighting`; with `--no-light-styles`, only style 0). Next to `sm_hub_1`'s fluorescent flicker (style 10, by the Asylum) the caged lamp beside it now flickers with the wall's lightmap. A prop entity that moves (a door's knob, a `prop_mover`, a prop parented to one) is sampled again where it is once it has gone 16 units from where it was last lit (`PropRenderer::light_instance`); the engine relights a model every frame at its current lighting origin, and the 16-unit step is *OpenBL's*. Until 2026-12-12 a moved prop kept the light of its map pose: the Ocean House's elevator cage lay at the foot of its shaft lit as at the top. Differences that remain:

- The indirect light is gathered once, with every lightmap style at its default brightness; the original also builds it once, with the styles' brightness at that moment (a style change redoes only the styled part).
- No PVS test before the line of sight, and every light's attenuation factor is capped at 1.
- **Embedded props** (centre inside solid): each side of the cube is sampled from just outside that side of the model's bounds, with all lights folded in.
- The shader's range term w is not known; OpenBL cuts each local light off at its range, as the bake does (and the `sm_pier_1` capture agrees).

**A character's lighting origin** (`client.dll`'s `C_BaseAnimating::SetupBones`, 0x100919c0, which hands the engine the point). It is the model header's illumination point (0xa8) moved into the world by the entity's render origin and angles, if the sequence playing is found in the character's own model or the models that model includes (0x1008d9d0). A choreographed scene's actor playing its scene's model (a `BaseAnim`, `MaleAnim` or `FemaleAnim`; [scripting/choreographed_scenes.md](scripting/choreographed_scenes.md#the-cinematics-animation-models)) fails that test: the server numbers such a sequence after the actor's own. Its lighting origin is then the middle of its world render bounds (`GetRenderBoundsWorldspace`), which `GetLocalRenderBounds` (0x10094350) builds from the posed hitboxes of its hitbox set. So it is lit where its body is, not where its entity stands on the scene's spot.
- OpenBL samples an NPC 40 units above where it stands. A scene's actor playing the scene's model is sampled at the middle of the box round its posed hitboxes (the first set's), sampled again each time that point moves 16 units (`CharacterRenderer::posed_center`). The player's body in a cinematic is sampled the same way.
- This matters in `sp_theatre`'s courtroom. The Regent's body sits in an opera box about 400 units from the scene's spot and 240 above it. Lit from the spot, his local lights were a stage spotlight and a blue spot by the box, neither of which reaches him, and the spot's cube is dark, so he was drawn nearly black. Lit where his body is, the blue point light at 380 176 200, about 20 units from him, is his brightest. That gives the original's pale blue face and bright red coat (footage at the courtroom's 28 and 83 seconds).
- Relighting the courtroom's actors as they move costs about 0.2 ms a frame at 10 steps a second, against 2.4 ms for all character updates, and less at higher frame rates.

**Checked against captures** (original ÷ OpenBL in linear terms; geometric mean over prop regions, red / green / blue, with the spread in natural-log terms). `sm_pier_1`'s arcade front (camera 4936.16 −813.63 −168.1, angles 4.70 / 89.48; lamps hang on the facade and three blue spotlights light it from below), 150 blocks of 40 × 40 pixels on the props: 1.01 / 1.01 / 1.00 with a spread of 0.13 / 0.20 / 0.20 (block medians; block means give 1.00 / 1.00 / 0.99). The previous model, which ranked lights by what reached the sample point (so the spotlights aimed past the facade's centre were dropped), kept lights inside a model's bounds in the cube and weighted the indirect light by a fitted 0.15, gave 1.41 / 1.50 / 1.53 with a spread of 0.36 / 0.47 / 0.51. The ranking without the cone did most of it (0.88 / 0.88 / 0.86), the range cut-off and the cone limits the rest. `sp_tutorial_1`'s office (two captures, 10 prop regions below the ceiling fan): 0.87 / 1.02 / 1.26 by region medians and 1.10 / 1.16 / 1.16 by region means (the previous model: 1.00 / 1.00 / 0.90 and 1.16 / 1.12 / 1.01). The office's props are dark, so their medians move in steps of one 8-bit level (10–40 %); the means are the steadier measure there. On `sm_hub_1` the NPC nearest the barrel fire is now lit by it (its light sits inside the barrel's bounds), and the 3D skybox's parking structure (which an earlier version turned black by lighting it per vertex from the lights inside it) is lit normally. Still open: captures from more rooms, and a capture of a model beside a flickering light.

Self-illumination blends to base × tint by base alpha, as for the world. Alpha-tested models discard pixels with a texture-kill instruction driven by a separate coordinate.

**Environment maps on models** (1,071 `VertexLitGeneric` materials) are added the same way as on the world (the `v2` model shaders add envmap × mask × tint after lighting). A model with `$envmap env_cubemap` uses the map cubemap nearest to it: its lighting origin for props, its chest height for NPCs. Checked on `sm_hub_1`'s alley manhole (a prop, station 4 in [PROXY_CAPTURE.md](PROXY_CAPTURE.md)): mean colour 14.8 13.5 9.6 in the original, 13.9 12.4 9.6 in OpenBL, and 4.3 1.8 0.2 without the envmap. On characters it is mostly small parts, such as the police officers' sunglasses.

### Model entities' pose

Static props are drawn as their meshes are stored. Model entities (`prop_dynamic`, `prop_physics`, `prop_destructable`, `prop_switch`, …) are animated models in the original, so their meshes are drawn posed by their first sequence, at its first frame, until they play another. For most models that changes nothing, but a few were modelled with their parts placed elsewhere than their animation holds them: `hw_cemetery_1`'s gates (`neogate.mdl`, modelled across X while its `idle` turns it 90° into its gateway, so OpenBL drew the gates sticking out across the paths), door knobs, manhole covers, switches, locks, a hanging corpse posed by its `ragdoll` sequence, palm trees, bats; 3 to 12 models a map (`posed by their animation` in the viewer's log). A prop that plays a sequence (its `LoopSequence`, a `SetAnimation`, a switch thrown; [scripting/props.md](scripting/props.md)) is posed anew in steps through it: 60 a second, the poses between the sequence's frames sampled as the original blends them, and 256 in all, each step's mesh made once and kept (`PropRenderer::set_entity_pose`). A model of one bone is not stepped: its stored mesh is carried whole by the bone's pose, sampled each frame. A posed prop's box, leaves and lighting follow its pose (`sp_ninesintro`'s cab is driven 2500 units from its origin). Ornaments (`prop_dynamic_ornament`) are not drawn here but merged onto whoever wears them, by the character renderer.

### Body groups

A model's meshes are grouped in body parts, each with one or more models. An entity's body value (Source's `m_nBody`) picks one model per part: part *i*'s model is `body / base % count`, `base` being the product of the model counts of the parts before it (the header's body-part table at 0x140 / 0x144, 16 bytes a part: name, count, base, model offset). `StudioRender.dll` decodes it so when it sets up a part (0x2c0149b9, and in its draw loop at 0x2c014a47); `client.dll` does the same (0x100af919, 0x100b1d2d). Almost every character has one model per part, so its body value changes nothing; no shipped map sets a `body` key and `vampire.dll` has no `SetBodyGroup` input, so props (which OpenBL draws with each part's first model) never need another. Ming Xiao's monster has a body part per tentacle, each a tentacle and an empty model, so bit *i* of her body value hides tentacle *i* ([scripting/ming_xiao.md](scripting/ming_xiao.md)).

OpenBL builds every model of every part into a character's geometry, notes each mesh's part and model, and draws the meshes whose model the entity's body value picks (`render::body_part_model`, `CharacterRenderer::Model::shows`). The value comes from the entity's `body` key and from the simulation (`sim::Entity::body`), in the frame's snapshot (`EntityState::body`), and is saved when it differs from the map's. Until 2026-12-15 OpenBL drew the first model of each part whatever the body value.

**Decals.** `StudioRender`'s `AddDecal` (0x2c016920) projects a decal onto the models the body value shows when it is added (it sets each part up through 0x2c014980 with the body it is given), and OpenBL does the same (`CharacterRenderer::add_decal`). The original's decal draw (0x2c017f90) does not look at the body value again, so a decal on a model the body later hides stays drawn where that model was. *OpenBL's:* each decal's triangles are kept by the part and model they lie on, and those on a model the body no longer shows are not drawn. A blood decal on one of Ming Xiao's tentacles goes with the tentacle.

### Normal maps on models

94 `VertexLitGeneric` materials have a `$bumpmap`, 57 of them with an `$envmap`. They are mostly structural scenery props, monsters, furniture and weapons, plus a few characters (VV's body, the Chang brothers). The original draws them with `vertexlit_and_unlit_generic_bump`, which lights per pixel:

- the vertex shader passes the tangent, binormal = cross(normal, tangent) × w, and normal, all in world space. Every model stores a tangent per vertex ([formats/models.md](formats/models.md));
- the pixel shader takes the normal map's texel × 2 − 1 in that frame, normalised (through a normalisation cube map);
- it evaluates the ambient cube with that normal: the squared components weight the +/− face of each axis;
- it adds up to two local lights, each max(n·l, 0) times a colour from the vertex shader. As in the plain shader, `$halflambert` would switch to (n·l × 0.5 + 0.5)², but no material sets it;
- if the sum's largest channel exceeds 2^2.2 (4.59479), it scales the whole colour down to it, which keeps the hue. Only the bump-mapped shader clamps;
- the result times `$color` and the base texture; the envmap is reflected about the bumped normal and masked by the normal map's alpha, before tint and contrast, as for the world.

OpenBL evaluates the ambient cube and the two local lights (above) per pixel with the bumped normal, and reflects the envmap as the original does. It leaves out the clamp: in linear terms it would start at a light level of about 28 (4.59^2.2), far above anything seen. The compiled tangents are not always unit length or perpendicular to the normal, and 9.5% of all vertices have none usable (zero, where the texture coordinates collapse). OpenBL makes them perpendicular and keeps the plain normal where nothing is left. Characters skin the tangent like the normal.

## Eyes (`Eyes`)

391 materials: `$basetexture` is the white of the eye, `$iris` an iris disc with an alpha mask. Each eye is its own small mesh, a cap about 0.5 units in radius on human heads. Its `MdlMesh::material_type` is 1, and its parameter names its eyeball (`MdlModel::eyeballs`); on Doris and the Killer alike, the left eye's mesh names the eyeball at +z.

**The iris projection.** The iris is projected onto the eye the way StudioRender's `R_StudioEyeballPosition` (0x2c0502c0) does it:
- The eye looks from the eyeball's centre (its bone's pose times `origin`) straight at a view target. With none set, it looks along −`forward`, the way it rests: out of the head on the side where the eyeballs sit.
- It is turned 2 × `z_offset` to the side (0 on the heads checked).
- `right` = forward × up and `up` = right × forward.
- The iris texture's coordinates are u = 0.5 − s·right·(p − centre) and v = 0.5 − s·up·(p − centre), with s the eyeball's `iris_scale`.
- `CharacterRenderer` computes the two rows per eyeball and frame in model space, puts them in the eye mesh's material rows 4 and 5 (`MaterialParams::transform2_u`/`v`, which the eyes shader does not otherwise use) and flags them with `kIrisProjected`. The shader applies them to the skinned position.
- An iris spans 1 / `iris_scale` units: 0.5 on Doris (scale 2) and 0.55 on the Killer. That agrees with the 0.58 of the eye opening measured on the original. The earlier front projection of the mesh's texture coordinates, (uv − 0.5) / 0.58 + 0.5, still draws eyes whose mesh names no eyeball.

**The lids.** They follow the gaze, as `R_StudioEyelidFACS` has them ([formats/models.md](formats/models.md#structures)). Where only the iris turns, Doris looking up over her glasses would look out under half-closed lids.

**Where the eyes look:** [ANIMATION.md](ANIMATION.md#eyes).

Not done: the small specular glint near the pupil, and `$vampire` (10 materials).

## Unlit surfaces (`UnlitGeneric`)

Base texture × vertex colour, with no doubling.

## Additive surfaces

`$additive` adds a surface's colour to what is behind it. How much of it depends on what the base texture's alpha is for:

- **No alpha, no self-illumination.** `LightmappedGeneric` and `VertexLitGeneric` drop `$selfillum` and `$basealphaenvmapmask` when the base texture has no alpha channel (VTF flags `ONEBITALPHA` or `EIGHTBITALPHA` unset: `ITexture::IsTranslucent`), in their instance init (`stdshader_dx8.dll` `0x100069f1`, `LightmappedGeneric_NoBump_DX8`; `0x10011bb3`, `VertexLitGeneric_DX8`). OpenBL read such a texture's alpha as 1 until 2026-12-07, so the whole surface glowed at full brightness: `hw_hub_1`'s jeweller's front (`stone/jewwlla`, DXT1, `$selfillum 1`) shone white whatever its light (`RenderMaterial::self_illum`, `MaterialSystem::load`).
- **On the world** (`LightmappedGeneric`), an additive material whose alpha is its self-illumination mask (`$selfillum`) or its envmap mask (`$basealphaenvmapmask`) adds its lit colour whole: the alpha is no opacity. This is Source's rule (`SetAdditiveBlendingShadowState`: ONE, ONE unless the texture counts as translucent). `sp_giovanni_5`'s rosette of light on the pit's floor (`objects/ritual_light`, a `func_illusionary` lying on the floor, alpha at most 29 of 255) is one: taken as opacity, the alpha left a tenth of it.
- **On models** (`VertexLitGeneric`), an additive self-illuminated material shows its texture's own colour, unlit, added by its alpha. This is fitted to footage, not read: the same map's shafts of light (`beam.mdl`, 1,124 triangles of overlapping rays, alpha at most 16 of 255) are about three times as bright in the original as the little light that reaches them makes them with the alpha as opacity, and blown out to white with the world's rule.
- Other additive materials add their colour times their alpha, as before.

Checked against footage of the original: the doorway's first sight of the shafts and the rosette under the camera's last frame match in place and strength.

## Fog and the 3D skybox

**Fog** comes from `worldspawn` (`fogenable`, `fogcolor` 0-255, `fogstart`, `fogend`; 26 maps enable it) and is linear in view depth, blended on encoded colour like Direct3D's fixed-function fog: opaque and alpha-blended surfaces blend towards the fog colour, additive surfaces and particles fade out, `DecalModulate` fades to neutral. Code: `render/fog.hpp`, `shaders/color.hlsli`.

**3D skybox.** 42 maps have a `sky_camera`: a miniature scene (`scale` 16) in a sealed area of the map. In every one the camera's BSP area is an area of its own (`tests/test_bsp.cpp`), so OpenBL draws that area's faces, props and particles as the skybox and leaves them out of the main view. Each frame: the 2D sky, then the skybox seen from the sky camera's origin plus the eye position divided by the scale (same orientation) with the sky camera's own fog, then the world. As in `client.dll`'s `CViewRender::Draw3dSkyboxworld` (`0x1019d600`), the skybox's near and far planes are the view's divided by the scale (the projection's z translation, P[3][2], over the scale), so its depths are those of the world it stands for, and the depth is kept: after a skybox is drawn its caller (`0x1019de3f`) clears neither colour nor depth for the world. The world therefore covers the skybox only where it is nearer than the skybox's scaled-up scenery. Until 2026-12-21 OpenBL cleared the depth after the skybox, so world faces the maps leave behind the skybox's copy showed through it. In `hw_hub_1`'s alley (third person at −1896 −2023 −48, 20° up, yaw 118), a dark world wall 690 units away (face 9255, behind the alley wall's nodraw face) showed as a black card over the skybox's copy of the wall 274 units away. The original, driven to the same camera, shows the wall, and still shows it with `r_novis 1`, so the PVS is not what hides that face. Seen from inside walls with noclip, the same leak showed whole blocks of the world through skybox walls (`hw_hub_1`, `ch_hub_1`). The water views clip the world with an oblique projection, whose depths are not the skybox's, so in them the depth is still cleared after the skybox. **Where the sky is drawn.** Neither the 2D sky nor the 3D skybox is drawn when the sky cannot be seen from the view's leaf. `client.dll`'s view render asks the engine first (`0x1019ddfc`, `CVRenderView::IsSkyboxVisible`), and without it it draws neither (`0x1019de50`). The engine's answer is the leaf's contents bit 0x400, which it works out as a map loads (`engine.dll` `0x200bbc00`): the PVS rows of every cluster holding a leaf with a sky face are joined, and a leaf is marked if its cluster is in them. The maps' own leaf flags are all zero. OpenBL makes the same pass (`BspFile::sky_visible_leaves`; 987 of `hw_hub_1`'s 4375 leaves see the sky) and tests the leaf of the view's eye (the water reflection uses the real eye's). Leaves inside solid have no cluster, so a noclip camera inside a wall sees no sky and the view stays black, as in the original. Before this, OpenBL drew the 3D skybox's skyline there. The viewer now clears the frame to black (the RHI's default was a dark blue-grey, which showed wherever nothing was drawn when bloom and ambient occlusion were off). *OpenBL's:* from inside solid the original also draws the 3D skybox's miniature as part of the world (its area is not left out with no leaf to judge from; seen in `la_hub_1` as a dark sphere). OpenBL always leaves it to the skybox pass, so the view from inside a wall is black. Only a noclip camera gets there. The skybox fog's distances are world units, so they are divided by the scale in skybox space: measured on `ch_hub_1` against the original, the distant towers are fully fogged (fraction 1.0) and the street's end gate 0.9, which the scaled distances reproduce and unscaled ones do not (the towers then stay crisp).

**Fog strength (measured).** The original's fog is stronger than a straight line from `fogstart` to `fogend`: it matches 1 − (1 − f)², with f that linear fraction, as if the fog were applied twice. Fog fractions (how far a pixel moves towards the fog colour) measured against the original:

| Place | Original | Linear f | 1 − (1 − f)² (OpenBL) |
|---|---|---|---|
| `ch_hub_1`, far end of the street | 0.30 | 0.15 | 0.28 |
| `ch_hub_1`, far buildings | 0.71 | 0.41 | 0.66 |
| `sm_hub_1`, street lamps half way down the street | 0.37 | 0.18 | 0.32 |
| `sm_hub_1`, far end of the street | 0.61 | 0.36 | 0.59 |

Doubling the distance instead fits worse (it overshoots the far values). Whether fog uses view depth or radial distance is not settled; OpenBL uses view depth.

## Sprites (`env_sprite`)

`sm_hub_1` has 309 sprites: street-lamp glows, signal lights, police lights and a row of light cones in the 3D skybox. Of these, 265 have the "start on" flag (spawnflags 1); the rest wait for a script (traffic-light colours, for example). Each is one quad:

- **Material:** the `Sprite` shader (61 materials). `$spriteorientation` says how the quad faces the camera:
  - `vp_parallel` (the default): in the view plane;
  - `parallel_upright`: upright, turned about z;
  - `oriented`: fixed by the entity's angles;
  - `vp_parallel_oriented`: in the view plane, rolled by the entity's roll.

  `$spriteorigin` is the point of the picture placed at the entity's origin.
- **Size:** texture width and height × `scale`, in world units. The skybox's light cones (`volumelighta`, 256 pixels × 0.06 ≈ 15 skybox units, so 240 world units) fit this.
- **Colour:** the texture × `rendercolor` × `renderamt` / 255, on encoded values.
- **Render modes:** additive for `rendermode` 5 (`kRenderTransAdd`), 3 (`kRenderGlow`) and 9 (`kRenderWorldGlow`, 66 sprites over all maps), alpha-blended otherwise. Animated sprites step at the entity's `framerate`. Additive sprites fade out in fog.
- **Effects:** only `renderfx` 0, 2 and 14 occur. 2 (`kRenderFxPulseFast`, 12 sprites) pulses the amount by 16 / 255 × sin(8 t + entity index × 363), as in Source. 14 ("no dissipation") changes nothing in Bloodlines, because its client code has no distance fade for glows. No sprite sets `GlowProxySize`.
- **Glows** (`rendermode` 3 and 9) are depth-tested like other sprites. In the client DLL (`client.dll`, read from its code), the glow brightness is multiplied by the visible fraction of an octagonal occlusion proxy drawn at the glow's centre: 3 units in radius, or distance × 3/128 for mode 3, so that proxy keeps one size on screen. The sprite itself always has its world size: the scale function only animates the scale over time.
  - Only the world hides a glow's centre. 54 `sm_hub_1` glows sit inside the opaque globes of the curved street lamps (`pierlightb.mdl`). The original still draws them at full strength: the globe covers the middle of the glow, while the pole, palms, columns and NPCs behind the glow's quad are brightened. Measured with `r_drawsprites 0` against 1 from below and from above a globe (stations `lamp` and `c1` below); the radial profiles match OpenBL's within 2 to 3 levels out to 300 pixels.
  - OpenBL traces a line through the world each frame instead of the occlusion query.
  - An earlier OpenBL version hid glows enclosed by a prop, from a comparison with no sprites-off baseline from the original. The on/off captures showed that was wrong.

**Fades from material proxies**, evaluated per sprite with its distance and direction from the camera:

- **`PlayerProximity`** (the light cones, `volumelight*_proxyfade`): `$alpha` = distance × 0.001 − 0.2. A cone is invisible within 200 units and full at 1,200, so the flat card disappears as you walk under it. In the 3D skybox the distance is multiplied by the skybox scale.
- **`LampBeam`** (the street-light beams, `streetlight*_proxyfade`; read from `client.dll`): `$alpha` = 1 − |z|, with z the vertical part of the normalized camera-to-sprite direction. A beam fades as it is seen from below.
- **`LampHalo`**: `$alpha` = clamp((|z| − 0.25) × 1.35, 0, 1). The halo appears as you look up or down at the lamp.

**Checked against the original** on `sm_hub_1`. Each station was captured with sprites on, off (`r_drawsprites 0`, which also hides rain and the cables) and on again, so the sprites' share is measured directly. OpenBL's own share comes from a render against one with `--no-sprites`. The table gives OpenBL's summed sprite light over the original's, per channel; the original's sums also contain rain and cables.

| Station | Camera (x y z, pitch / yaw in OpenBL's convention) | Sprites | OpenBL / original (R G B) |
|---|---|---|---|
| `j1` | −1179.87 350.13 −39.94, 10.49 / 266.08 | traffic lights, `rendermode` 1 (green and yellow on, red off; the original's `streetlight_timer` disabled and the sprites set with `ent_fire` to match) | 0.93 0.97 0.99 |
| `w3` | −2019.87 −2049.87 40, −2.68 / 83.67 | the tattoo shop's wall lamps, `rendermode` 5 | 1.00 1.00 1.01 |
| `c1` | −1999.87 −2099.87 40, 14.04 / 182.88 | skyline light cones (3D skybox) and a lamp-globe glow | 1.03 1.04 1.06 (cones alone 0.87) |
| `lamp` | −1839.87 −2179.87 −39.94, 13.35 / 58.92 | a lamp-globe glow from below | 1.39 1.43 1.91 (about 2 levels brighter across a wide, faint ring) |

**Play once** (spawnflag 2). Turned on, the sprite runs through its frames once at its `framerate`, then turns itself off: `vampire.dll`'s `CSprite::Animate` (`0x1042ee50`) adds the frames passed and, past the last (frame count − 1) with spawnflag 2, calls `TurnOff`; without it the frame wraps. `TurnOn` starts the frames over. The frame count is that of the material's `$basetexture` (what Source's server asks `modelinfo->GetModelFrameCount` for); `sim::EnvSprite` reads it from the texture's header. `sm_pier_1`'s lightning bolts (`sprites/lightning`, 4 frames, `framerate` 10) are such sprites, turned on every 1 to 10 s by `logic_timer`s that light their glows for 0.35 s: each bolt shows for 0.3 s. Until 2026-12-22 OpenBL ignored the flag, so after its first strike each bolt stayed on and the storm never let up.

Not done: scale animations. `VTMBRemastered_Viewer --no-sprites` hides all sprites.

## Ropes and cables

`keyframe_rope` and `move_rope` entities (2,448 over all maps; 99 in `sm_hub_1`, making 76 ropes). Each one with a `NextKey` hangs a rope from its own origin to that entity's, with its own `Width`, `Slack`, `Subdiv`, `TextureScale` and `RopeMaterial`. Chains of keyframes (telephone lines from pole to pole) are one rope per span.

**The `Cable` shader** (8 materials; `vsh/cable.vcs` and `psh/cable.vcs`, read from the shipped files). The engine supplies two colours per vertex: the lighting where the rope is, and a light direction expressed in a frame built from the rope's direction and the strip's side direction. The pixel shader multiplies the base texture by that lighting and by the normal map dotted with the light direction, plus a constant. The base texture's u runs across the rope and v along it, and the normal maps (`cable/cablenormalmap`, 16 × 4) shade it as a round cable. The lighting is clamped to `$minlight` and `$maxlight`; the clamping happens in engine code, so its exact form is not known. Some rope materials are `UnlitGeneric` instead (Christmas lights, alpha-tested).

**OpenBL**:

- **Shape**: a chain of `Subdiv` + 2 nodes (`Subdiv` 0 to 8) with equal links, hanging at rest under gravity (`anim::rope_rest_nodes`, solved by relaxation), drawn as a Catmull-Rom curve through the nodes, about one point every 12 units.
- **Slack**: the chain's length is the straight distance plus **0.15 × `Slack`**. With the whole `Slack`, the telephone cables on `sm_hub_1` (spans of about 800 to 1,000 units, `Slack` 70 to 80) hang about 170 units below their poles: into the traffic-light view (station `j1` in [Sprites](#sprites-env_sprite)), where the original shows no cables, and in deep curves across station `c1`, where the original's run nearly straight to the pole. Fitted on `c1`'s capture (the original's cables isolated by its `r_drawsprites` on/off pair, which also hides cables): the original's lines are a median 3.6 pixels from OpenBL's at 0.15, and 5–10 pixels at 0.1 or 0.2. The cables in view there belong to five-span chains, so spreading one `Slack` over a whole chain (0.2 per span) would fit about as well; no capture yet shows a single-span rope.
- **Strip**: `Width` units wide, turned about the rope's direction to face the camera. v advances by 4 texels per unit at `TextureScale` 1, and larger scales stretch the texture (the Valve Developer Community's `move_rope` page). Chains, caution tape and Christmas lights then come out about 1.3 times longer than square.
- **Light**: at each node, the mean of the six faces of the prop-lighting ambient cube with all lights folded in ([Models](#models-vertexlitgeneric)), encoded (^(1/2.2)) and clamped per channel to `$minlight`–`$maxlight`, interpolated along the rope. The normal map's light direction is taken as the strip's facing, so the shading term is the normal map's z. The engine's light direction and constant are not known. Unlit materials take the base texture alone.
- `Type`, `Collide`, `Barbed`, and ropes moving between keyframes are not modelled. Ropes are not culled. `VTMBRemastered_Viewer --no-ropes` hides them.

## Beams (`env_beam`)

Lasers and arcs between two entities, drawn by `render::BeamRenderer`: strips facing the camera, jagged by their noise, the texture tiled and scrolling along them, added to what is behind. They are drawn after the opaque world and before the translucent pass. [scripting/beams.md](scripting/beams.md) has what they do and which drawing choices are OpenBL's.

## Translucent order

The original draws translucent things in BSP order, back to front from the eye, as Source does:

- **World surfaces.** A face lying on a BSP node is drawn between the node's far and near sides. Detail faces lie on no node (7,380 of sm_hub_1's 11,906 world faces); each is drawn in the nearest leaf whose face list holds it.
- **Entities** (props, characters, sprites, brush entities) are registered in every leaf their bounds touch and drawn in the nearest one. In a leaf, the world surfaces come first, then the entities, farthest first.

OpenBL follows this with one queue per view (`render/translucent.hpp`, `formats/draw_order.hpp`): each renderer lists its translucent items with their BSP slot and distance, and the queue draws them in order. Water comes first. A particle effect is one item, placed by the bounds of its current particles. Sprite bounds are half the picture's larger side around the origin; props use their model bounds, characters a 32 × 32 × 72 box. With the skyline light cones of `sm_hub_1`, placing sprites by their origin alone put the skybox's translucent building facades over them (0.60 of the original's cone light); with their bounds the cones measure 0.87 as before.

## No base texture

A material that names no `$basetexture` at all (`shadertest/lightmap`) is drawn lit and otherwise plain, as Source draws it. The purple checkerboard is for a texture that is named and missing.

<a id="refract"></a>
## Refract glass

Five scenery materials use the `Refract` shader: glass that bends what is behind it by a dudv map (`$refractamount`), tints it (`$refracttint`) and adds a reflection (`$envmap`, `$envmaptint`). None has a base texture. All are models' materials. With [Realistic Glass](#realistic-glass) on (the default), OpenBL bends and tints what is behind them, as the original's shader does (`prop.hlsl`'s `ps_refract`: the view copied before the first pane, at the pixel moved by the dudv value times the amount, times the tint, the reflection added). With it off:

- **The rain on Santa Monica's windows** (`santamonica/rain_refract_dudv`: amount 0.01, no reflection) is clear glass, and not drawn.
- **The others** (the fish market's ice, the Malkavian mansion's life tube, the Ventrue tower's plastic wall) are drawn as their reflection alone, added to what is behind them.

**On a character** (Blood Shield's `highlights/Bloodshield_character` and `_Hit_character`, drawn over the body as render fx 0x24 and 0x25): OpenBL bends and tints. While the view is drawn into the screen feedback's target (as it is for the shield's screen overlay), it is copied once drawn (`ScreenFeedback::copy_scene`) and the body drawn again into the view from the copy, against the view's own depth (`CommandList::resume_render_target` goes on with a target, keeping what is in it; `CharacterRenderer::draw_refraction`; `skinned.hlsl`'s `kRefract`): the copy sampled where the pixel is, moved by the `$dudvmap` (0.5 none) times the amount, times `$refracttint`, the `$envmap` reflection tinted `$envmaptint` added. (Until 2026-12-12 the body was drawn over the copy, without the view's depth, and showed over anything nearer.) Refracting particles are drawn from the same copy first, as the original orders them ([PARTICLES.md](PARTICLES.md#refracting)). The amount is a share of the frame's size: the game's only registered `Refract` is `Refract_DX80` (`refract_ps11` with `refract_model_vs11`; `fxc/refract_ps20` ships and nothing registers it), which samples the copy with `texbem` and sets its bump matrix to `$refractamount`, times 0.015 when that is over 0.1 (`stdshader_dx8.dll` `0x1000b5cd`). So 10 moves a whole dudv value 0.15 of the frame. (Until 2026-12-12 OpenBL took the amount as pixels, 10 for a whole value, and the ripples hardly showed.) Obfuscate's `highlights/Obfuscate_character` is drawn the same way over the player and what they hold, at the strength of the cover ([scripting/disciplines.md](scripting/disciplines.md#obfuscate)); under 1, the rest is the frame as it is.

## Broken glass

A `func_breakable_surf` ([scripting/props.md](scripting/props.md#func_breakable_surf)) is drawn as its brush until it breaks. Then its panes left are drawn instead.

**The pieces** (`game::broken_glass_pieces`; `WorldRenderer::set_broken_glass`):
- Each run of panes left up a column is one quad, and around each missing pane goes a jagged edge.
- They are drawn in the glass's face material's `$crackmaterial`, `ShatteredGlass`, at the place in the translucent order of the glass's own batch. The brush's batches, and the decals on them, are no longer drawn.
- Each piece's texture is one of the client's `models/brokenglass/glassbroken_*`: the solid one, or an edge by its type and style.
- Each vertex carries the piece's texture coordinates, the brush face's own coordinates (for the crack, `$detail`), and the face's lightmap at that point.
- `world.hlsl`'s `kShattered` shades them as `ShatteredGlass_DX8` does (`stdshader_dx8.dll`, `Init` `0x1000e020`, `Draw` `0x1000e270`, `psh/shatteredglass_envmap` decoded): piece × crack × (0.7 × lightmap + 0.3) in gamma space, plus the nearest cubemap × piece × `$envmaptint`. The alpha is piece × crack.

**The shards** (`game::GlassShards`; `render::ShardRenderer`, `shard.hlsl`) are drawn as quads of `effects/fleck_glass1` or `2`, colour × texture, alpha-blended, fogged, both sides, back to front. They come after the beams and before the translucent pass. *OpenBL's:* the original sorts them with the translucent entities.

## Decal materials on brush faces

A material with `$decal 1` is drawn over the surface it lies on: Source offsets its depth wherever it is used. Maps rely on it with brush faces laid in the very plane of the ground: the fallen leaves of `ch_temple_1`'s garden are `decals/details/leaves` on `func_illusionary` slabs a unit thick, one of them with its top exactly at the ground's height. Drawn as any translucent face, such a face and the ground fight for each pixel, and the whole face comes and goes with the view. OpenBL lifts a brush face of a `$decal` material 0.1 units off its plane as the map loads (`kDecalFaceLift`, as the infodecals' pieces are lifted), which holds to about 1,500 units from the eye with the 2-unit near plane.

## Detail props

The `dprp` game lump ([formats/maps.md](formats/maps.md#detail-props-dprp-v2-dplt)) places small models across the outdoor maps: 134,490 in all, up to 25,434 on one map (`sp_observatory_1`). This version has no detail sprites: every entry is a model, mostly `grassa`/`grassb` (12 triangles each), weeds and pebbles. Each stores one light colour (`ColorRGBExp32`), plus optional extra light styles in `dplt`.

**Materials.** Every detail model's material is `UnlitGeneric`, even the pebbles (`rocksmall`), and the grass and weeds are `$translucent`. Their textures are mid-bright (`grassa`'s opaque texels average 110 / 120 / 78), so unmodulated they would glow at night. The engine must therefore multiply them by the stored colour. OpenBL treats that colour like a luxel: lit colour = base × light in linear terms, as for the world. The extra styles are added at their default brightness. On night maps much of the grass has no light at all (more than half of `sp_observatory_1`'s, a map without sky ambient light), and it draws black.

**OpenBL.** When the map loads, every prop's mesh is transformed into world space with its light per vertex, merged per material, and grouped by the cluster of its leaf (`DetailPropRenderer`). The groups are culled like the world ([Visibility](#visibility)). Opaque materials draw first. Translucent ones are blended without depth writes, after the opaque world, props and characters, their cluster groups from far to near. Unlike the original's per-item translucent queue, nothing is sorted within a group.

Not known: the original's draw distance and fade for detail props. OpenBL draws them at any distance. The cost is within measurement noise (about 2 ms per frame with or without them on `sp_observatory_1` and `hw_cemetery_1` at 1600 × 900). `VTMBRemastered_Viewer --no-detail-props` hides them.

## Character shadows

Bloodlines replaces Source's single top-down shadow with its own settings: `cl_v_shadows` (0 none, 1 "Simple", 3 "Soft"; the shipped `config.cfg` has 3) and `cl_v_shadow_count`, "the number of shadows drawn per character". The materials are Source's render-to-texture ones: `engine/shadowbuild` draws a model's silhouette (`ShadowBuild`, `$nocull`), and `engine/rendershadow` projects it, with the `Shadow` shader's lerp(1, shadow colour, shadow alpha) multiplied into what is behind it. Its DX8 help text adds `$falloffamount` 0.9, "amount to brighten the shadow at max dist".

**Observed in the original** (GOG 1.2 without the Unofficial Patch, windowed, each view grabbed with `cl_v_shadows` 3 and 0 and divided pixel by pixel):

- **Casters**: characters only, one shadow each. NPCs cast; so does the player in third person, unless in noclip.
- **Receivers**: the world only. The console reports that `engine/rendermodelshadow`'s `ShadowModel` proxy fails to initialise, so no shadow falls on a model.
- **The light**: the brightest light at the character. Beside `sm_hub_1`'s barrel fire (`light_spot` at 772 −2321 −83, intensity 1000) the bums' shadows point away from the fire. With the player stepped away from it along y = −2320, the shadow follows the street light at 585 −2345 15 (intensity 2000) once that light is stronger: pointing towards the fire at 100 and 140 units from it, under the feet directly below the street light, and west once past it. In the `sp_tutorial_1` office, whose lamps reach the player only weakly, there is no shadow at all.
- **Shape**: a short, soft-edged silhouette at the feet, about shoulder-wide and a little longer, offset away from the light. Even the fire, lower than the bums' chests, puts the shadow on the ground beside the feet, so the projection is not from the light's position.
- **Strength**: the core keeps 0.28 / 0.37 / 0.41 of the encoded colour (R / G / B; two bums, about 150 units from the camera, where `sm_hub_1`'s fog has not started), a bluish shadow colour of about (73, 96, 106). The darker floor behind the barrel gave 0.24 / 0.30 / 0.33, the same hue.
- **Count**: at runtime `cl_v_shadow_count` reads 1 (default 2). Setting it to 2 or more, or `cl_v_shadows` to 1 or 2, while a map is running removes the shadows instead of adding more, so only one shadow per character has been seen.

**OpenBL's own, not the original's** (`CharacterRenderer`, `shaders/shadow.hlsl`; since 2026-12-14). Until then OpenBL copied the shadow above: one silhouette from the brightest light, projected orthographically, tilted at most 20° from straight down. Walking through `ch_glaze_1`'s restaurant showed that copy's quirks. Its light and direction were chosen again only every 16 units walked, so between steps the shadow jumped from one side of the player to the other. One light cast at a time, and it went from full to nothing at the brightness cut-off. Whatever the light's height, it lay on the floor round the feet. It also darkened glowing surfaces, such as the bar's lit strip. OpenBL now does this instead:

- **Lights.** Each of the character's two local lights ([Models](#models-vertexlitgeneric)) casts a shadow.
  - **Strength:** as dark as that light's share of all the light reaching the character: its arriving luminance over both lights' plus the ambient cube's mean, × 2, so a light bringing half the light casts a full shadow.
  - **Fade-in:** a smoothstep from 0.125 to 0.375 in lightmap units, instead of a cut-off. As in the original, the fire bum (0.55) casts one and the `sp_tutorial_1` office (under 0.1) casts none.
  - **Updates:** the lights are taken again every frame, from the character's lighting. A moving NPC's lighting is sampled again every 16 units or 10°, the player's every 4 units or 5°. Each shadow eases towards its strength with a 0.15 s time constant. A third slot lets a light the lighting drops fade out while its replacement fades in.
- **Depth maps.** Each casting light gets its own 256 × 256 target, with the character drawn as that light sees it. The view is a perspective from the light, holding 48 units round the character's centre (36 units up). A directional light is seen from 2048 units along it, and a light within that reach from just outside it. The depth from the light is stored in 24 bits over R, G and B (`encode_shadow_depth` in `color.hlsli`), since the render targets are 8-bit colour. Maps are drawn each frame, for the shadows the main view can see.
- **Receivers.** Shadows fall on:
  - the world's faces in the leaves within 160 units across and from 64 below to 160 above the feet;
  - displacements;
  - the static props, except those in the 3D skybox, translucent ones and prop entities. A prop's triangles face their front when clockwise (Direct3D's winding).
  - other characters within 256 units of the feet (since 2026-12-21): their opaque, lit, solid meshes as posed this frame, skinned again in `shadow.hlsl`'s `vs_skinned` (flexes and cloth left out) and pushed 0.25 units off their surfaces, drawn after the characters (`CharacterRenderer::draw_shadows_on_characters`), without the contact shadow. Alpha-tested cards (hair) and self-illuminated or unlit meshes are left out, as are a fading or burning body and the view model. Not under Simple, whose blob is for the ground.
  - prop entities (`prop_physics`, `prop_dynamic`...) within 256 units, as they stand this frame (`PropRenderer::moving_shadow_receivers`, `shadow.hlsl`'s `vs_model`): their opaque, lit, solid meshes, pushed 0.25 units off; not those posed bone by bone in the shader, fading or in the 3D skybox.

  All of these must be opaque and lit, and not self-illuminated: a glowing surface keeps its glow. They are gathered again once the feet have moved 48 units, with the old buffers kept for 64 draws. They are drawn 0.25 units off their surfaces after the world and the props, so the characters cover them.
- **Each pixel**, for each light, compares its depth from the light with the map's.
  - A blocker search (3 × 3 four-texel gathers, 3 texels apart) finds how far what is in the way is from the light.
  - The penumbra that a light 2.5 units wide leaves across that gap sets the radius of a 16-tap Poisson disc (1 to 6 texels). Each tap is a bilinear compare of four texels. The shadow is therefore sharp at the feet and softer towards the head's end.
  - It fades out over 192 units past what casts it, and falls only on surfaces facing the light (a surface turned away has none of that light to lose).
  - Each light's shadow multiplies by lerp(1, (0.285, 0.375, 0.415), shadow) on encoded values (the original's measured colour), and fades to neutral in fog.
  - A light below the chest casts a floor shadow only from the legs: its rays through the rest of the body go up.
- **Contact shadow:** a soft disc at the feet, whatever the lights. It is 20 units in radius, half as dark as a full shadow at its middle, on surfaces facing up within 20 units of the feet's height. Ragdolls have none.
- **In first person** the player's body is posed as in third person but not drawn, and casts the player's shadow (`PlayerBody::shadow_only`); the first-person gun and its hands cast none. They had cast their own, a pair of hands and a gun floating in the air with no body under them. The original casts no shadow of the player in first person. The unseen body's animation events (sounds, particles, ornaments) are not fired, as the original does not animate it; none with shadows off or in noclip.
- **Code notes.** The three lights are called one by one in `ps_main`: written as an `[unroll]` loop, glslang's output drew no shadows. Walked through `ch_glaze_1` (20 frames at 6 a second), the new shadow stays at the feet and moves smoothly from frame to frame. The copy's lay left of the player at frame 4, right at frame 12 and behind at frame 16.
- **Cost:** on `ch_hub_1`'s walk, frame times stay within noise. The pass drawing the depth maps takes about 0.5 ms, against 0.34 ms for the copy's silhouettes.

**The options' Shadows** (`cl_v_shadows`; `client.dll` `0x100d7fc0` turns it into `cl_simpleshadows` and the projected material):

- **None** draws no shadows.
- **Simple** draws no depth maps. From the same lights onto the same receivers, it stretches `engine/simpleshadow` (a round, soft-edged blob; its brightness × 1.5 is the shadow) over the body as each light sees it: 24 units to each side, 44 up and down when seen side on, foreshortened as the light rises (round from straight above). The original's blob was not seen working (see Count above).
- **Complex** makes one bilinear compare per light, a hard edge.
- **Soft** is the default, described above.

The mode is set with `CharacterRenderer::set_shadow_mode`, and reaches the shader in its push constants.

Not done: shadows on characters (their own or each other's) and on moving props. `VTMBRemastered_Viewer --no-shadows` turns shadows off.

## Levels of detail

A model's `.vtx` has up to eight levels of detail over the same vertices, each with a switch point (the first 0; a negative last one is a shadow-only LOD, never drawn). Most NPCs have six or seven (switch points such as 15, 25, 45, 55, 65), most scenery one, ground items several small ones (1 to 12).

**StudioRender's choice** (`StudioRender.dll` `0x2c004b50`): the distance from the view to the model's world box (0 inside it); the model's size on screen, the viewport's height times the distance in normalised device coordinates between two view-space points a unit apart at that distance (height × proj[1][1] / distance); the metric 100 over that. With more than one drawn LOD the metric past LOD 1's switch point is stretched by `engine.dll`'s factor, 2 − Geometric Detail / 5 (`0x200a4500`; 1 at High, 2 at Low): (metric − switch₁) × factor + switch₁. The LOD drawn is the first whose next switch point is beyond the metric. At 1280 × 720 and 75° the metric is about 0.08 × distance: an NPC's first switch at 15 comes at about 190 units.

**Each view its own.** The eye StudioRender measures from is `engine.dll`'s `r_origin` (`0x20a6ced0`, handed over at `0x200a688e`), which `CRender::ViewSetup3D` (`0x20078ea0`) sets from the view being set up. `client.dll`'s `CViewRender::DrawHighEndMonitors` (`0x101919e0`) draws each monitor through `RenderView` with a view at its `point_camera`, so a model on a monitor takes its LOD from that camera. The Mandarin on Johnny's TV in `ch_glaze_1` is about 1,500 units from the player but about 60 from `cam_mandarin`, so he is drawn whole there.

**OpenBL** (`render/model_lod.hpp`, once a frame from the main camera, with the fades; again from each monitor's camera before its picture is drawn, and the main camera's put back after them): props (`PropRenderer::update_lods`) and characters (`CharacterRenderer::update_lods`) load every LOD's triangles after LOD 0's in the model's index buffer, and each mesh draws its range for the instance's LOD. *OpenBL's:* at Geometric Detail High, LOD 0 everywhere (the original switches at High as well); below it, the original's choice. Decals, collision and screens keep LOD 0's triangles; the model panel is always LOD 0. The water's reflection and refraction and the 3D skybox keep the main camera's choice (not checked against the original). Until 2026-12-14 monitors kept it too, so at Geometric Detail below High the Mandarin on Johnny's TV was drawn at his coarsest LOD. Tests: "Geometric detail: StudioRender's level of detail" (`tests/test_session.cpp`). Monitors: checked in the viewer, where the Glaze TV at Geometric Detail 1 matches its picture at High (mean difference 0.0005 of a level).

## Output gamma

The options' Gamma, as the original's hardware gamma ramp (`shaderapidx9.dll` `0x2a023260`: each 8-bit value i shown as (i / 255) ^ (monitor gamma / 2.2), the monitor's gamma 2.45 − 0.5 × (`cl_v_gamma` − 1) from `engine.dll` `0x200718d0`). OpenBL's RHI draws the frame into a copy of the window's size and shows it through `shaders/gamma.hlsl` as its last pass (`rhi::Device::set_output_gamma`), so the HUD and menus take it as the original's ramp gave them it. At the default 1.5 the exponent is 1 and there is no pass. Screenshots take the frame as shown. Measured on two captures of `ch_hub_1` at 3 and at 1 against 1.5: within a quarter of a level of the curve.

## Anti-aliasing

*OpenBL's* as an option. The original multisamples only when started with `-mat_antialias`: `engine.dll` `0x200876bf` sets the video mode's flag 0x40 for it (beside `-resizing`, `-mat_softwaretl` and `-mat_novsync`), and `shaderapidx9.dll` `0x2a016736` turns the sample count, 2 to 16, into a D3D multisample type if `CheckDeviceMultiSampleType` accepts it. Its options have no control for it. OpenBL's Video page has Anti-aliasing: Off, 2x, 4x (the default) or 8x, saved as `mat_antialias`, the sample count ([UI.md](UI.md#options)).

- **The window.** The window pass draws into multisampled colour and depth images of the window's size, and resolves them (the samples' average) into the swapchain image, or into the output gamma's copy, at the pass's end (`rhi::Device::set_msaa`). A new count takes effect at the next frame, with the swapchain made again.
- **Pipelines.** A pipeline is built for each sample count as passes of that count bind it (`VulkanPipeline::handle`). The window's count is built when the pipeline is made.
- **Render targets** can be multisampled too (`create_render_target`'s samples). They resolve into their texture at each pass's end and keep their samples, so `resume_render_target` draws on over them.
- **The screen-feedback scene** (Celerity's trails, Obfuscate, `Refract` particles, Blood Shield) takes the window's count. It is resolved before it is copied, so the copies refract a smoothed frame.
- **Single-sampled targets.** Water's reflection and refraction, monitors, character shadows and the model panel stay single-sampled. They are only ever sampled as textures.
- **GPU limits.** A count the GPU cannot draw both colour and depth with drops to the next lower one.
- **Capture runs** (`--screenshot`, `--shots`) draw single-sampled, as their reference shots were made, unless given `--msaa N`.

**Alpha to coverage.** Alpha-tested surfaces (foliage, fences, grates) would keep their stair-steps inside the texture, so the opaque pipelines of the world, props, characters, detail props and ropes turn the pixel shader's alpha into coverage when drawn multisampled (`rhi::PipelineDesc::alpha_to_coverage`). Their pixel shaders then see specialization constant 0 (`kAlphaToCoverage`, `shaders/color.hlsli`). An alpha-tested texel covers as many samples as its alpha is past the reference, over a pixel's width: (alpha − reference) / fwidth(alpha) + 0.5, clamped. That sharpening keeps the texture's edge where the test puts it, and every other draw covers all its samples. Drawn single-sampled (1x, capture runs, water's and monitors' targets), the test cuts as before: the `la_hub_1` capture at 1x differs from the build before only where its NPCs walk and the HUD's bars move. At 4x, the trees' leaves against the lit windows lose their stair-steps.

**Checks.** At 1 sample, captures are pixel-identical to before: `la_hub_1` with and without gamma, and the `ch_lotus_1` pool. At 4x, 23,000 of the 1.44 million pixels at the `la_hub_1` test spot change by more than 8 levels, all on edges (cables, legs, kerbs). Obfuscate, Celerity, the gamma pass, water and the haven TV draw as at 1x.

**Cost.** Measured walking in `la_hub_1` at 1920x1080 without vsync (RTX 4060 laptop). The frame's wait for the GPU went from 0.04 ms at 1x to 0.1–0.25 ms at 4x and 8x. The frame rate varied more between runs than between settings, since frames are CPU-bound.

## Brush entities that move

A brush entity is drawn in batches of its own, which the simulation's state can hide and move, if it has a name (`targetname`), a parent (`parentname`), or a class that moves or goes by itself (doors, buttons, breakables, physboxes, pushables, trains...: `moving_class` in `src/render/world_renderer.cpp`). The rest are merged into the world's batches. A parent is enough: a door's room number is a `func_illusionary` with no name, parented to the door, and it swings with it (it stayed in the doorway before). So is the class: across the 101 maps, 271 unnamed ones (110 `func_door_rotating` opened by use, such as the Ocean House boiler room's chain-link gate, 11 `func_door`, 68 `func_breakable`, 33 `func_breakable_surf`, 39 `func_button`, 7 `func_physbox`, 3 `func_pushable`) were drawn where the map put them until 2026-12-10, while the simulation moved or broke them.

**Culling.** A batch is culled by where its faces are in the map (their boxes and clusters). One whose entity has been moved is culled by its box moved with it, against the frustum alone. Culled as in the map, an open door vanished whenever its doorway was out of view, leaving its knobs in the air.

## Visibility

Each view draws only what it can see (`formats::ViewVisibility`). That takes three tests:

- **The PVS**: the clusters in the potentially visible set of the eye's cluster (the map's visibility lump).
- **Area portals**: the clusters in an area reachable from the eye's area through open portals (the map's areas and area portals lumps).
- **The frustum**: the view's left, right, bottom and top planes, from its view-projection matrix.

An eye in solid or outside the visibility data sees everything.

**Area portals.** 518 portal entities over all maps: 237 `func_areaportal` and 281 `func_areaportalwindow`. 224 of the `func_areaportal`s have `StartOpen` 0, and nearly all of those name a door (`func_door_rotating`, `func_door`) or a `func_brush` as their target: the portal closes the area behind a closed door. OpenBL draws doors closed (entity I/O comes in Phase 2), so those portals start closed; the rest, with `StartOpen` 1 or no key (open, the FGD default per the Valve Developer Community), and every `func_areaportalwindow` is open. A `func_areaportalwindow` draws its `target` brush (a `func_brush`) itself, faded by the viewer's distance to the brush's bounds: at the `TranslucencyLimit` opacity (0 in every shipped map) up to `FadeStartDist`, rising linearly to opaque at `FadeDist`, as Source's `C_FuncAreaPortalWindow` does. OpenBL draws that brush in the translucent queue with that opacity (opaque materials fade by it alone). Drawn opaque, it hid the inside of `sm_pier_1`'s arcade behind a black doorway; with the fade the doorway matches a capture of the original (camera 4936.16 −813.63 −168.1, angles 4.70 / 89.48, about 220 units from the brush: opacity 0.24). Beyond `FadeDist` the portal could close for culling; it stays open. A portal's `portalnumber` is the key of its two area-portal records. `ViewVisibility::set_portal_open` changes one, for scripts later. Leaves in area 0 (solid, outside the map) are not affected.

- **World**: each opaque material batch keeps its faces grouped by the clusters they lie in: those of the leaves listing the face, or, for brush entities and displacements, those of the leaves the face's bounds touch. Each group keeps its bounds. A view draws the groups with a cluster in its PVS and bounds in its frustum, and adjacent groups merge into one draw. Decals are grouped the same way, by the clusters of the faces they lie on. Translucent faces are culled as one item per batch, by the leaves their bounds touch and the bounds. Water is not culled.
- **Props, characters, particle effects**: drawn if one of the leaves their box touches is in the PVS and the box is in the frustum. **Sprites**: their leaves only. A prop the simulation moves (a knob on a door that swings) has its box and leaves found again where it now is; left where the map put them, a knob vanished whenever the closed door's place was out of view.
- **Views**: the 3D skybox uses the sky camera's eye, and monitors their camera's. The water reflection uses the real eye's PVS, since the mirrored eye is often inside solid.
- **Characters** outside the main camera's PVS and every monitor camera's are not animated (a monitor's PVS counts since 2026-12-14: the haven newscaster, seen only through `news_camera`, stood in his bind pose on the TV), save a choreographed scene's actors, which always are, and the player's body while a cinematic has its puppet. A character's box and leaves follow its posed bones (24 units round them), its leaves found again once the box has moved 16 units, so a body a cinematic carries far from its entity is drawn where it is. What a character holds (a weapon, an ornament) is seen when its holder is. Their cloth settles again when they come back, as on the first frame.

Culled and unculled renders are pixel-identical at a fixed time (`--time`) on five views of `sm_hub_1`, `sp_tutorial_1` and `ch_hub_1`, and, with area portals, on four views each from the player start of `sp_giovanni_2a`, `sp_giovanni_2b`, `ch_temple_1` and `sp_tutorial_1` (the maps with the most closed portals). One view of `sm_warehouse_1` differs by 274 faint pixels, as it already did before area portals and decal culling; not yet explained. Area portals take the `sp_giovanni_2a` start view from 2.00 to 1.37 ms per frame. `VTMBRemastered_Viewer --no-area-portals` opens every portal. Frame times at 1600 × 900 on an RTX 4060 laptop, measured as the slope between 300 and 1,200 frames: `sm_hub_1` 1.8–2.8 ms against 7.2–11.4 ms without culling, `sp_tutorial_1` 0.2 ms against 2.2 ms. `VTMBRemastered_Viewer --no-cull` draws everything.

### Occlusion culling (tried, shelved)

The original has none: lump 9 (occlusion) is empty in every map, no map has a `func_occluder`, and `engine.dll` has no occlusion code. OpenBL tried a CPU hierarchical depth buffer ("Hi-Z", 2026-12-13): each frame the main view's opaque world faces were drawn at 320 pixels across, conservatively (outline edges only claim pixels they cover whole; each pixel holds the farthest depth in it), and every box the view culls was tested against its levels. Renders stayed pixel-identical on `la_hub_1` and `ch_hub_1` views with culling on, and it hid 23% of the world's triangles and 18% of the props tested at the `la_hub_1` start (10% and 5% at `ch_hub_1`'s), but frames got slower: `la_hub_1` 7.26 → 9.48 ms, `ch_hub_1` 15.0 → 16.2 ms (RTX 4060 laptop, 1600 × 900). Frames are bound by the CPU (the simulation, mostly), the buffer cost about 1 ms to draw, what it hid was cheap to draw, and hiding world runs split merged draws. The code is on the local branch `shelved/hi-z-occlusion`; it would pay only where the GPU is the bottleneck.

## Cubemaps drawn from the map

*OpenBL's* (the Video page's Sharp reflections, on by default; saved as `mat_sharp_reflections`). The map compiler drew each map's cubemaps at 32 × 32 a face, so everything that reflects them (glass, marble, cars, wet streets) shows a smear. OpenBL draws them again from the map itself as it starts, at 256 × 256:

- **Made at load.** Each `materials/maps/<map>/c<x>_<y>_<z>` cube is made 256 a side with every mip, its faces the stored ones scaled up bilinearly (`render::prepare_cube_upscaled`, on the load's workers), so every material made with it already holds the cube that is drawn into later. `cubemapdefault` stays as stored.
- **Drawn in the map's first frame** (behind the loading screen), before anything else: from each cubemap's origin, six views of 90 degrees (`MapScene::draw_cubemaps`), each into a 4x multisampled target. Each view is copied into its face (`rhi::CommandList::copy_to_cube_face`, mirrored left to right, as a face is read from inside the cube), and the cube's mips are made from it (`generate_mips`). Each face looks along its axis with its up the opposite of the axis its rows run along, in the cube faces' order and convention (+X, -X, +Y, -Y, +Z, -Z), since the shaders look up the cube with the world-space reflection vector.
- **What the views show:** the world, the 3D skybox and sky, props, ropes, detail props and sprites, in the world's fog, each view picking its models' levels of detail from its own eye. They leave out characters, particles, beams, breaking glass, water and monitors, since those move or are drawn for one view. Surfaces in these views that reflect show the scaled-up stored cubemaps (one bounce, as the compiler's).
- **Cost.** `la_ventruetower_1b`'s 27 cubemaps (162 views) take 220 ms to record. The most a map has is 40 (`hw_warrens_3`). At 256 a side with mips, a cube is 1.6 MB of video memory.
- **Capture runs** (`--screenshot`, `--shots`) keep the stored cubemaps, as their reference shots were made, unless given `--cubemaps N` (N a side; 0 as stored). The option applies from the next map loaded.

## Static prop fades

7,920 of the 24,409 static props fade out with distance: those with flag bit 0, which every prop with a fade distance has. Read from the original's `engine.dll`: when the map loads, it keeps min², max² and 255 / (max² − min²) per fading prop. Each frame, from the main camera's position (client.dll passes it once per frame, with a factor of 1 unless the player zooms), it takes the squared distance d² to the prop's origin:

- d² ≥ max²: not drawn;
- d² ≤ min²: drawn normally;
- otherwise drawn translucent with opacity (max² − d²) / (max² − min²), linear in the *squared* distance.

The opacity is kept on the prop and used in every view, so props in the 3D skybox or seen in a monitor fade by their distance from the player, not from that view's camera. Most props fade between 2,250 and 2,500 units, or 1,500 and 2,000; some `sm_hub_1` building pieces already from 760 to 1,280. No prop entity uses `fademindist`/`fademaxdist` (the six that set them turn the fade off).

OpenBL draws a fading prop whole in the translucent queue: opaque meshes alpha-blended by the opacity without writing depth, translucent ones with their alpha times it. `VTMBRemastered_Viewer --no-prop-fade` keeps every prop solid. Not yet compared with the running game.

## Monitors (`func_monitor` + `point_camera`)

A `func_monitor` is a brush entity whose screen faces use a material with `$basetexture engine/camerarendertarget` (in the shipped maps always `dev/dev_tvmonitor1a`: the picture times rolling scanlines, additive). Its `target` names a `point_camera`. Bloodlines cameras aim with a `look_dest` point (their angles are always 0), and set the picture's angle with `FOV`. Some cameras are parented to moving props (`parentname`); OpenBL keeps them at their map position for now.

OpenBL gives each visible monitor its own 512 × 512 render target. Each frame, before the main view, it draws the scene from that monitor's camera into the target, leaving out monitor screens. Checked against the original on two stations ([PROXY_CAPTURE.md](PROXY_CAPTURE.md)): the hospital monitor shows the same room with the same framing and orientation. The haven TV shows the newscaster, logo and scrolling ticker; OpenBL's picture is darker. Not yet confirmed: whether `FOV` is horizontal or vertical (the pictures are square), the original's render-target size, and how bright the picture should be.

**Hidden entities.** Entities with `StartHidden 1` are invisible until a script shows them, so OpenBL does not draw them: brush entities (138 `func_brush`, 164 `func_physbox`, 41 `func_illusionary`, 11 `func_monitor`, ...), `prop_*` entities and NPCs. Examples are the haven TV (off until switched on) and the hospital's `monitor_1_dead`, a static screen shown once its camera is broken; without this the static covered the live picture. Scripts often show such entities as soon as the map loads (the haven bum in `sm_hub_1` starts hidden and greets the player at once), so which ones are visible in play needs the map scripts (Phase 2). `VTMBRemastered_Viewer --show NAME` draws a hidden entity anyway (brush entities, props and NPCs), as `ent_fire NAME ScriptUnhide` does in the original.

## Water (`Water`)

90 materials. At DirectX 9 the original draws them with the shader it registers as `Water_Old_dx80_dx81_dx90`: the vertex shader `water_vs20_old` and the pixel shaders `waterrefract_ps20_old` and `waterreflect_ps20_old` (in `shaders/fxc/`; the newer single-pass `water_ps20` ships too but nothing registers it). Read from the compiled code:

- **Two passes.** The refraction pass draws the refraction target (the scene below the surface) times `$refracttint`. The reflection pass draws the reflection target times a Fresnel weight, (1 − max(cos, 0))⁴, where cos is between the view direction and the normal-map normal in the surface's tangent frame. No `$reflecttint` appears in the DX9 shaders. OpenBL adds the two (the blend states are set by the engine binary and are not read).
- **Distortion.** Both targets are sampled at the pixel's screen position plus an offset from the dudv map (`$bumpmap`, signed bytes; [formats/textures.md](formats/textures.md)). The offset is a displacement along the surface: amount (`$refractamount` or `$reflectamount`) × (du × tangent + dv × binormal), in world units, projected by the view-projection matrix and divided by the pixel's depth. The result is used directly as a texture offset (twice the size of the true projected shift). The dudv and normal maps share a transform (`$bumptransform` or `$bumpoffset`, scrolled by `TextureScroll`) and step through their 29 frames together.
- **Water fog.** While drawing what lies below a water surface, the world's vertex shaders fog by the length of the view ray under the water: view depth × max(water z − z, 0) ÷ (eye z − z), with the material's `$fogcolor`, `$fogstart` and `$fogend`.

Every water material names the same two targets, `_rt_WaterReflection` and `_rt_WaterRefraction`, so the original has one reflection and one refraction per frame, for one surface height. OpenBL does the same. OpenBL groups the upward-facing water faces by height (within 2 units) into water planes (21 of the 101 maps have water, with 1 to 12 planes; the Warrens have the most), picks the nearest plane in view, and draws the two targets at the window's size before the main view. A plane counts as in view when its bounds are in the frustum and one of the clusters its faces lie in is in the eye's PVS. The original draws its water views only when the engine finds water there: `CViewRender::ViewDrawScene` (client.dll) takes them when `CVRenderView::GetVisibleFogVolume` returns a water volume, and that walks the tree from the eye, nearest first, passing over solid leaves, nodes outside the frustum and nodes not in this frame's PVS, and takes the first leaf with water (engine.dll 0x20081470). Without the PVS test, a pool behind a building cost two scene draws a frame (most of the frame's water time at the `hw_hub_1` start, where none shows). Water at other heights samples the same targets, as in the original:

- **Reflection:** the camera mirrored about the plane, with the projection's near plane moved onto the water (oblique clipping), so only what is above the surface is drawn. The picture is also flipped left to right, which keeps the triangle winding.
- **Refraction:** the normal camera, clipped to what is below the surface (a unit of overlap keeps the shore closed), in the water fog.

All three views draw the same things. The original's `CViewRender::ViewDrawScene_EyeAboveWater` sends the reflection, the refraction and the main view through one `DrawHelper` (flags 0xd2e, 0x1515 and 0x560 or 0xd60), which draws the world, the opaque entities and the translucent ones in each: its reflection shows entities too, and `r_watercullenable` (0 by default) is its only culling by height. The colours combine on encoded values, as in the original. Materials without `$refracttexture` show their fog colour instead, as does all water with `VTMBRemastered_Viewer --no-water`. Water and monitors are left out of both targets. Only the upward-facing water faces are drawn; the few others are the sides of water volumes. Across the `ch_lotus_1` pool at 1600 × 900, the two passes take a release build from about 6 to about 8 ms per frame (a debug build from 19 to about 29 ms).

**Checked** on `ch_lotus_1` (station 10 in [PROXY_CAPTURE.md](PROXY_CAPTURE.md), looking down into the pool): the floor shows through and warps as much as in the original. The warp amplitude, estimated as temporal change ÷ spatial gradient over 24–60 frames, is 3.7 px against the original's 3.8 px on lightly blurred frames, and 5.6 against 6.8 px on more blurred ones. The original's warp breaks into horizontal streaks a few pixels tall, which OpenBL does not reproduce; they look like how the hardware samples the signed dudv texture. Colours over the pool are within 10% except blue (18 against 22 of 255), but the stone rim beside the pool is about 30% darker in OpenBL as well, so that difference is the room's lighting, not the water.

**Reflections differ, deliberately.** From a level view across the same pool (camera 760.13 0.13 −194.94), the original's far half of the pool is almost black: the refraction fogs out along the long underwater ray, and no reflection of the red beams or lanterns shows. OpenBL reflects them clearly at that angle. Whether the original drops the reflection there (blend state, cheap water, or the shader's constants) is not settled. OpenBL keeps its reflections as an improvement rather than matching the black water.

**Cheap water.** The original's `watercheap_ps20_old` draws `$fogcolor` plus the water's `$envmap`, sampled with the eye vector reflected about the normal-mapped normal and weighted by (1 − cos)² (not the expensive shader's fourth power), with no refraction or tint. OpenBL blends from expensive to cheap water between `$cheapwaterstartdistance` and `$cheapwaterenddistance` from the eye, per pixel (the help text in the shader DLL calls this a transition). `$forcecheap` water is cheap everywhere. In the 3D skybox, the distances are divided by the skybox scale, as for its fog, and cheap water needs no render targets. So the open sea around `la_dane_1` (skybox water, `dev_waterbeneath2`, cheap from 500 to 1000 units) now shows the cubemap's waves instead of flat fog colour.

**From below.** The map has no separate underside faces: the downward-facing faces with the `$bottommaterial` that the map compiler is given are not in the BSP (in `hw_warrens_4` the faces with `dev/dev_waterbeneath2` face up too). The engine draws the same surface from below with the material its `$bottommaterial` names: 19 shipped water materials name `dev/dev_waterbeneath2`, a `Water` material whose bottom is itself. In `hw_warrens_4` and `ch_temple_2` the map pakfile replaces it with a `WaterWarp` material. `WaterWarp` is not a separate pixel shader: the DX8 shader DLL lists the name beside `Water_Old_dx80_dx81_dx90`, and the only `WaterWarp` program shipped is a DX8 vertex shader (`vsh/waterwarp_old.vcs`) that builds the same screen-space distortion as the water refraction. OpenBL draws it as water.

Captured in the original (`hw_warrens_4`, the eye 22 units under the surface at −1184 −4736 −2425): looking up, the surface shows a strongly warped picture of the tunnel above, with the waterline a dark wavy edge; looking level, the floor and walls under water are only lightly fogged, and the surface overhead at a grazing angle continues the wall below.

OpenBL, when the eye is below a water plane:

- **The surface** is drawn with its `$bottommaterial`, with the normal pointing down. The refraction target holds what is above the plane (no water fog); the reflection target holds the scene below the plane, mirrored, in the water's fog (the whole mirrored path is under water). The Fresnel weight (1 − cos)⁴ makes it reflect at grazing angles.
- **Underwater fog.** An eye in a water leaf (BSP contents) sees everything through that water's fog (`$fogcolor`, `$fogstart`, `$fogend`), counting only the part of each view ray below the surface: the water fog formula above, extended to an eye below the surface.
- Against the captures, the structure matches (the warped underside, the wavy waterline, the reflected wall at grazing angles). OpenBL is darker: 0.86 of the original's brightness above water in this map (the Warrens' bump-mapped lighting), 0.78 for the floor seen under water, and about 0.6 for the surface seen from below. Not yet explained.

**Not done:** expensive water in the 3D skybox (no targets there; it shows its fog colour until cheap water takes over; the shipped skybox sea, `la_dane_1`'s, turns cheap from 500 / 16 units).

## Enhanced water

*OpenBL's:* the original has none of this. With the Visual page's Enhanced Water on (the default, saved as `mat_enhanced_water`), water gets four things the original's `Water_Old` shaders do not do ([Water](#water) is the vanilla look, which the option off keeps):

- **The sea at the Santa Monica pier.** `sm_pier_1`'s sea is a water volume whose material is `water/invisible_water` (`UnlitGeneric`, `%compilenodraw`, `%compileWater`, fog colour {22 20 10}, 1 to 400 units): the map compiler keeps its fog for an eye inside it and draws no surface, so the original shows the sky box's black bottom beside the pier and under it. It is the only map whose water volume's material is not water. OpenBL finds such water leaves as the map loads (`sm_pier_1`'s five, surface at −623) and lays one surface at their height across the whole map and 16384 units past it, drawn with `dev/dev_water2` (the same fog; reflection and refraction 50, `dev/water_dudv`, `dev/water_normal`), tiled every 384 units. It is a water plane like the map's own, seen everywhere, so it gets the reflection and refraction targets. What the map draws (the beach, the rocks, the pilings) stands in front of it.
- **Lamps glinting off the waves.** Up to eight lamps above the water (`game::ShaftLights`, as for [the light shafts](#light-shafts), with the same strength without their style), between 8 and 1200 units above the plane being drawn, in the eye's PVS, whose mirror image about the surface is on the screen or near its edge (the nearest lamps, picked first, were inland on the pier map; the sand there is displacement over open leaves, so a test of the leaf under the lamp did not tell). Each adds a sharp highlight, pow(n·h, 600) × 4, with the waves' normal tilted 1.6 times as much, fading to nothing 1500 units from the lamp. On the pier, the lamps along it streak the sea under it warm; in `ch_lotus_1`'s pool, the red lantern and the ceiling light streak across it.
- **Soft shores.** The refraction target keeps its depth (`rhi::RenderTarget::depth_texture`), so the water knows how much of it the eye looks through: the distance to what the refraction drew there, from that depth through the refraction's oblique projection (view distance = d / (depth − a·x/P₀₀ − b·y/P₁₁ + c), with (a, b, c, d) its depth row and x, y the screen position), less the surface's own. Where that is under 16 units the warp, the refraction's tint and the reflection fade out, so the water meets the ground without a seam, and a faint light rim (0.05) shows where it is 2 to 10 units deep.
- **Less tiling, richer waves.** A second layer of the material's own normal and dudv maps, 1.75 times larger, turned 50 degrees and drifting its own way (−0.011, 0.017 a second), is blended with the first, so the waves no longer repeat in a grid.

Not under water (the underside has no glints or shores), not in the 3D skybox (its water has no targets), and cheap water keeps the original's look. Capture runs (`--screenshot`, `--shots`) draw without it unless given `--enhanced-water on`; `--enhanced-water off` turns it off for any run.

**Checked:** `sm_pier_1` from the sea south-east of the pier (5800 −1900 −400, 10° down, yaw 140): the pilings and the pier's underside reflect in the sea, and the lamps streak it warm in front; off, the view below the pier is black. Under the pier (3600 −1500 −560, yaw 30) the pilings stand in water to the pier's end. `ch_lotus_1`'s pool (760 −150 −170, 20° down, yaw 40): the two lamps streak across it and the waves show where off they are faint; standing in it (station 10's place), the 24-unit-deep pool keeps its warp and tint. A first version clamped the depth formula's divisor to be positive; it is negative in this projection (depth 0 to 1, right-handed), so every pool read as dry and lost its waves, tint and reflection.

## Enhanced rain

*OpenBL's:* the original's rain is its particle effects ([PARTICLES.md](PARTICLES.md#where-effects-come-from): sprites of `DropletFast` that follow the player, with splash and ripple children where they land). With the Visual page's Enhanced Rain on (the default, saved as `mat_enhanced_rain`), OpenBL draws its own instead, after the ideas of current games' rain (a volume of drops anchored to the world and wrapped about the eye, an occlusion map from above, streaks from the drop's motion past the camera, splashes on the surfaces it reaches, distant rain as layered sheets):

- **When.** Wherever a precipitation emitter (`env_particle`, `attach_type` 11) is on: the rain is as heavy as the strongest, by its ramped rate (`sim::EnvParticle::rate_scale_at`), so `sm_hub_1`'s comes in with its `rain_on_timer` over 10 seconds as the original's does. Those emitters are then not drawn (their map or scripted effects are given rate 0 and hidden); the option off draws them as before.
- **Where it can fall** (`game::RainCover`). A grid of 192 × 192 columns 16 units across about the eye (3072 units a side), each holding the height where rain in it ends, as half floats: stepping down from 1000 units above the eye's level (its height in steps of 256, kept until the eye is three quarters of a step past it) to 700 below, the first point in an outdoor leaf (contents bit 0x800, the original's own test: [PARTICLES.md](PARTICLES.md#where-effects-come-from)) starts the column. Rain falls there if the sky is open straight above it (the first face up is `Sky` or `Sky2D`, or nothing), down to the first solid, window, grate, water or moving brush, or to where the column leaves the outdoor leaves first (found to about a unit), whichever is higher. A column with no outdoor point, or under a covered sky, gets none. Columns that end on a surface are marked, and only those splash. A worker thread fills the grid nearest the eye first, on its own copy of the world's collision, 256 columns a batch, each batch shown as it is done; columns are kept by their place in the world (a ring), so moving on fills only the new ones. Until a column is done it shows no rain.
- **The drops** (`render::RainRenderer`, `shaders/rain.hlsl`). Up to 16 000 (by the rain's strength) in a box 1400 units across, from 500 below the eye to 1000 above it, anchored to the world and wrapped about the eye, so they do not swim with the view. Each falls at 560 units a second (± 20%), carried by a light wind that gusts slowly ((45, 25) units a second, ± 30 and 20; across, a drop is where the wind's sum over the time since the hour has carried it, worked out on the CPU), and is hidden below its column's end, so none falls under a roof or into an arcade. A drop is drawn as a streak: its motion past the camera over 0.022 s (a moving eye tilts the rain toward it), at least 6 units long, a quarter of a unit wide or a pixel at least (its light spread over the pixel, so far drops thin out instead of turning into lines of white). Faded toward the box's sides, top and bottom, and within 40 units of the eye.
- **Splashes.** 2500 ripples at once within 450 units of the eye, each at a new random place every 0.35 to 0.85 s, on columns that end on a surface (not where rain leaves the outdoor leaves: a canopy the collision does not hold): a ring 3 to 6 units across spreading flat over 0.35 s, with a short glint where the drop struck.
- **The distance.** Three cylinders about the eye (600, 1000 and 1400 units) carry streaks of rain too far for drops, from 600 below the eye to 1200 above, cut where their column has no rain.
- **Light.** Rain is lit by the night (a dim, cold ambient), by up to eight lamps near the eye (`game::ShaftLights`, within 900 units: (1 − d / reach)², brighter seen toward the lamp, a Henyey-Greenstein phase with g 0.6, at most 6), and by the lightning; fogged as the world is.
- **Lightning.** When the maps' lightning comes on (an `env_sprite` of `lightningglow`, lit by their `logic_timer`s for 0.35 s), the sky, the rain and the frame flash: a quick double flicker that dies away over about a second. The Visual page's Sky Flashes (saved as `mat_sky_flashes`) turns this off; the maps' own lightning sprites stay. Its thunder: [AUDIO.md](AUDIO.md#storm-sounds).

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--enhanced-rain on`; `--enhanced-rain off` turns it off for any run.

**Checked:** `sm_pier_1` (4400 −700 64, 5° up, yaw 200): a dense storm leaning in the wind, the lightning brightening the sky and rain; off, the original's sparse streaks. The spawn tunnel has no rain inside, and rain falls past its arch. Under the colonnade south of the pier road (4400 −510 −235, 35° down, yaw 270) no rain falls and nothing splashes; the road and pavement past the pillars ripple. `sm_hub_1`: the rain and the wet streets come in together with the timer. Splashes were first crowns of droplets: a few pixels each, they read as white blocks, and the ripples replaced them. The shader first found a column's slot with `%`, which the compiled shader did as unsigned for the negative cells, so south of y 0 it read columns 2048 units away and rain splashed under the colonnade; it is taken by floor now. The drops were first placed across by the wind now times the time: as the wind gusted, that swept them sideways at up to 2000 units a second ten minutes in, against their streaks' lean; they take the wind's sum over the time now.

## Wet reflections

*OpenBL's:* the original's wet streets are their materials as drawn: a dull cubemap's glint at most, with nothing of the lamps and signs over them. With the Visual page's Wet Reflections on (the default, saved as `mat_wet_reflections`), ground the rain falls on mirrors what is drawn above it, by screen-space reflections (`render::WetReflections`, `shaders/wet_reflections.hlsl`):

- **How wet.** The world's wetness (`FadeGlobalWetness`, [scripting/reactions.md](scripting/reactions.md#wetness)), or the rain's strength where that is more (`sm_pier_1` rains from the start with its wetness at 0). The reflections need no Enhanced Rain, only rain or wetness: either builds the grid of where rain stops.
- **Which ground.** Where `game::RainCover`'s column ends on a surface ([enhanced rain](#enhanced-rain)), seen at that height (within 14 units, more with distance) and facing up (the normal from the view's depth, upright past 0.75, fully past 0.92): not under a roof, an awning, a colonnade or a car. A thin prop shelters nothing: a column that meets a prop's hull looks 32 units to both sides along x and along y, and where the rain reaches the ground on both sides of either (24 units or more below the hull), the column ends on that ground, the higher side's. A lamp post, a hydrant, a sign or a railing so leaves the ground round it wet; a car or an awning keeps the ground under it dry. (At first a lamp post's column ended on its top, leaving a dry 16-unit square at its foot: lighter than the wet ground round it, without ripples.) Each column also keeps how glossy its ground gets wet, by its material's `$surfaceprop`: water and slime none (they mirror on their own), grass, dirt, sand, gravel, mud, foliage, carpet and cloth 0.15, wood 0.5, the rest (concrete, asphalt, tile, brick, rock, metal, glass) fully; a prop's hull 0.7. Faded out over the last 30% of the grid's reach about the eye.
- **The march.** At half the view's size, once its translucent pass is drawn (so the lamps' glows and the signs are in it): the eye's ray reflected off the ground and marched through the view's depth, 28 steps growing by 1.26 from 3 units (up to 3000), each pixel's start offset by a noise; a step that passes behind what is drawn, by less than the step and a bit, is refined over 5 halvings, and the scene's colour there is the reflection, faded near the screen's edges and as the ray grows long. A ray that crosses the sky past 400 units takes the sky's colour. Rays leaving the screen show nothing.
- **Over the view.** Blurred down the screen over 3.5% of its height, so lamps and signs stretch into the streaks of a rough wet street; weighted by Schlick's Fresnel for water (2% looking straight down, most along the street), the ground's gloss, the wetness and the fog; the wet ground under it darkened by 22%. Drawn before the rain and the light shafts.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--wet-reflections on`; `--wet-reflections off` turns it off for any run. Not under water, nor in the water's reflection.

**Checked:** `sm_pier_1`'s road at eye height (4150 −780 −235, 3° down, yaw 200): the wet road and paving mirror the railings, the lamp post, the lit windows, the street lamp's glow and the pier sign's blue, in streaks; with Enhanced Rain off (the original's rain) the same. From the deck above (64 units up, 8° down) little shows but the darkening, as Fresnel has it. Under the colonnade (4400 −510 −235, 35° down, yaw 270) the floor is unchanged. `sm_hub_1`'s alley by the haven (−1700 −3100 −45, yaw 90, the rain and wetness fired with `--input rain_emitter,SetRateScale,1 --input world,FadeGlobalWetness,1`): the pillars and the lit end of the alley in the asphalt, over the original's own wet sheen; the strip under the eaves stays as it was.

## Puddles

*OpenBL's:* with the Visual page's Puddles on (the default, saved as `mat_puddles`), wet ground ([wet reflections](#wet-reflections)) gathers puddles, drawn by the same pass:

- **Where.** Ground the wet reflections take that is flat (upright past 0.96, fully past 0.99) and holds water (gloss past 0.6, fully past 0.9: not grass, dirt or wood), under the highest places of a noise fixed in the world (value noise, 70% at 150 units across and 30% at 45 for ragged edges): past 0.73 just wet, spreading to past 0.65 fully wet, about a fifth of such ground over a map. They stay put as the camera moves.
- **How.** A puddle mirrors sharply (the blur down the screen at 15% of the wet street's), and darkens what is under it by 40% (a wet street by 22%).
- **The rain's rings.** While it rains, a drop lands in each 22-unit cell every 0.6 to 1.1 s, each time at a new place, its ring spreading at 28 units a second and fading over its life. The rings' slopes, turned into the view, shift what the puddle mirrors (up to 1.8% of the screen near the eye, less with distance); on a wet street outside puddles the shift is a quarter of that.

Wet Reflections off with Puddles on: only the puddles mirror. Capture runs (`--screenshot`, `--shots`) draw without them unless given `--puddles on`; `--puddles off` turns them off for any run.

**Checked:** `sm_pier_1`'s road at eye height (as above): darker patches across both lanes, the cop, the lamp post and the lamps sharp in them where the wet road streaks them. The `sm_hub_1` alley by the haven has none: it falls in a gap of the noise (4% of it past the threshold at full wetness, from the noise worked out on the CPU). A first threshold (0.72 to 0.62) left puddles rare on the pier road (painting the mask showed the noise low there); a looser one (0.68 to 0.58) covered half the deck.

## Lamp shadows

*OpenBL's:* with the Visual page's Lamp Shadows on (the default, saved as `mat_lamp_shadows`), the lamps nearest the player have the props cast shadows from them onto the world. The original's lightmaps were baked with the world's brushes blocking light but not its props, so a table, a barstool, a railing or a crate stands in its lamp's light with none under it. Code: `openbl/render/lamp_shadows.hpp` (`LampShadows`), `PropRenderer::draw_shadow_casters`, `shaders/lamp_shadow.hlsl` and `lamp_blocked` in `shaders/world.hlsl`; the viewer's `pick_shadow_lamps`.

- **Which lamps.** Each frame, every point and spot light of the map (its `world_lights`) in the eye's PVS and within its reach of the eye is scored by the light it brings to the eye (its brightness times its light style, over its attenuation there). The four best past 0.12 cast. A lamp coming in or going out fades over half a second, so lamps trade places without a pop. None under Bach's holy light.
- **Its reach.** Its radius when it has one; otherwise where its brightest channel over its attenuation falls to 0.08. Held to 160 to 1400 units.
- **Its map.** 1024 × 1024 depth, one per lamp. A spot looks along its direction, wide enough for its outer cone plus 10° (30° to 150°); a bulb (a point light) looks straight down over 150°.
- **What casts.** Props within the lamp's reach whose meshes are opaque (not translucent, alpha-tested, self-lit or unlit) and drawn at least half opaque. Not one within 16 units of the lamp, taken as its fixture. Not characters: they cast [their own](#character-shadows). Not the world: its shadows are already in the lightmaps.
- **What takes them.** World faces (flat and bump-mapped), not props or characters. At each pixel the lamp's light is worked out as the bake would have it (brightness × how much the face faces it × its cone over its attenuation, in the lightmaps' terms). If the lightmap there has less than half of that, the lamp does not reach the pixel in the bake (a wall is in the way), so no prop can block it; the shadow comes in fully by 85%. Over 4 × 4 texels of the map, tent-weighted, the share the props are nearer the lamp than the pixel takes that light out, fading over the last quarter of the lamp's reach.
- **How it takes light out.** Half by the lamps' own colour (so a warm lamp's shadow is left in a cool lamp's light), half by darkening the light there by the same share. The bake's light and the lamp's worked-out light do not agree exactly; where the lamp's runs over in one channel, its colour alone would swing the shadow to the opposite hue. At least a tenth of the light is always kept.

Capture runs (`--screenshot`, `--shots`) draw without them unless given `--lamp-shadows on`; `--lamp-shadows off` turns them off for any run.

**Checked:** in `sm_diner_1`, the booth tables under their 60° spots: a soft shadow on the floor beside a table. The barstools under the counter's bulbs drop disc-shaped shadows on the floor in front of them, tinted by the other lamp's colour. The first version took the lamp's colour out alone: blue-purple patches where the lamp's worked-out light was more than the bake had. The `sm_pier_1` and `hw_hub_1` street lamps are narrow spots (40° to 60° across) about 200 units up, with few props in their pools, so the streets change little. A first picker took the lamps the light shafts chose; it left out the plain bulbs that light most rooms.

## Skin and eyes

*OpenBL's:* with the Visual page's Skin and Eyes on (the default, saved as `mat_skin_shading`), characters' skin and eyes are lit at each pixel with more than the original's vertex lighting gives them. Code: `shaders/skinned.hlsl` (`skin_light`, `eye_shine`), `RenderMaterial::skin`, and the eye in model space after the dynamic lights in the character's lights block.

- **Which materials are skin.** The `.vmt` files do not say, so OpenBL goes by name: an opaque, lit, not alpha-tested material under `models/character/`. Names with hair, teeth, tooth, lens, eye, beard, mouth or tongue in them are left out, and so are gibs and the werewolf's. The first-person hands (`models/hands/`, file names with hand in them, not their rings and bracelets) are bodies too: their textures hold the sleeves. A file named with head or face is a head, skin all over: it takes the shading at 60% to 100% by its colour. Any other is a body, whose texture holds the clothes too: it takes it by how much a pixel's colour is skin's (its chroma in skin's range in YCbCr, not too dark), at 60%.
- **Skin.** The ambient cube, the two local lights and the dynamic lights as the vertex lighting has them, worked out at the pixel. Each local light also comes out red round its shadow's edge, as light scattered under the skin does: 0.12, 0.03 and 0.015 of its colour (red, green, blue) at the edge, gone 0.3 either side (in n·l). A sheen: each local light's highlight (Blinn-Phong, power 24, times a Fresnel from 0.04), and the ambient cube mirrored at a tenth of the Fresnel.
- **Eyes.** On the original's eye shading (the iris and its projection unchanged), a wet eye's highlights: each local light's small sharp one (power 400, ×8), a catchlight from just above the viewer as bright as the surroundings there ×3, and the ambient cube mirrored at half a Fresnel from 0.02. The highlights fade out from 150 to 400 units, before an eye is too small to hold one without flickering.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--skin on`; `--skin off` turns it off for any run.

**Checked:** Doris in `sm_diner_1` and Mercurio in `sm_apartment_1`, in conversation (`--walk --talk NAME`): faces a little warmer, with a soft sheen on the forehead and nose; Mercurio's open eye holds a catchlight. With the red edge and the sheen at nothing, Doris's face matched the vertex lighting (mean red 104 against 105). A first version wrapped each light past the edge (red 0.55, green 0.25, blue 0.18), lighting the whole face: it came out orange and too bright where the diner's lights fall across faces at grazing angles. The patrons' brown top took some of the body shading (hence the body's 60%).

## Wet characters

*OpenBL's:* the original's wetness only makes the street materials shine ([scripting/reactions.md](scripting/reactions.md#wetness)): characters stay dry in the rain. With the Visual page's Wet Characters on (the default, saved as `mat_wet_characters`), characters out in the rain get wet, their skin with a film of water and their clothes and hair soaking dark, and dry again under cover. Code: `render::Wetness` (`src/render/include/openbl/render/wetness.hpp`), `CharacterRenderer::update_wetness`, the viewer's `update_wet_characters`, and `shaders/skinned.hlsl` (`wet_reach`, `wet_shine`); test: "Rain cover: wet characters, skin wet and dry fast, cloth slowly" in `tests/test_rain_cover.cpp`.

- **Who is in the rain.** Every character (the player's body and first-person hands too) has a wetness for its skin and one for its cloth and hair, 0 to 1. While the rain falls (its emitters' strength, [Enhanced rain](#enhanced-rain)), the rain cover's column over the top of a character's head says whether the rain reaches it: it does when the rain in that column stops below the head, not on an awning, a roof or a doorway's lintel above it. Indoors, or where the rain stops, they dry. Where the cover is not known yet (beyond its 3072 units round the player) they stay as they are. Weapons and ornaments take their holder's.
- **How fast.** At full rain skin is wet in 8 seconds and cloth soaked in 40; lighter rain is slower. Out of it skin dries in 60 seconds and cloth, holding its water, in 300, so someone who comes in from the rain stays dark-clothed for minutes after their face has dried.
- **From the top down.** The water starts on the head and shoulders and runs down: a point a share *d* down the character (its highest bone plus 8 units to its lowest less 4, posed) is wet by saturate((1.25 *w* − *d*) × 4) × saturate(4 *w*) for a wetness *w*. A short walk in the rain wets the shoulders, not the trousers.
- **Which materials.** Those the [skin shading](#skin-and-eyes) takes, with skin and cloth told apart in the same way, by name and then by colour on bodies (at 70%), and hair: an opaque character material named with hair or beard. A body's brown cloth or leather passes for some skin, so it darkens a little less.
- **What it does.** Soaked, cloth darkens to half its colour (linear) and hair to 60%, both with their saturation up by 30%; skin darkens to 92%. The water gives back each local light's highlight (Blinn-Phong times 0.1 plus water's Fresnel from 0.02) and the ambient cube mirrored times the Fresnel: on skin a sharp film (power 96, ×2; surroundings ×1.5), on hair a narrow glint (90, ×0.8; ×0.3), on cloth a faint sheen (10, ×0.25; ×0.2). The highlights fade out from 400 to 1200 units, before they flicker.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--wet-characters on`; `--wet-characters off` turns it off for any run.

**Checked:** `sm_hub_1` with the rain turned on (`--input rain_emitter,SetRateScale,1`), a minute in, in conversation (`--walk --talk NAME`). `prostitute_1`, out on the street (the rain in her column stops at the street, z −112, below her head): her hair darker with a glint, her shoulders and face with a film of water, her red top deeper. Knox, under the colonnade (no rain in his column): unchanged. Hair first darkened to half with a broad gloss (40, ×1.2; ×0.8), which lost her hair's red under a grey patch.

## Smooth lighting

*OpenBL's:* with the Visual page's Smooth Lighting on (the default, saved as `mat_smooth_lightmaps`), the world's lightmaps are filtered by a cubic B-spline over the 4 × 4 luxels round each pixel. The original's are filtered bilinearly over 2 × 2, so a shadow's edge or a lamp's pool shows its luxels (16 units each on most faces) as steps and creases. Code: `lightmap_reads` in `shaders/world.hlsl`, `formats/lightmap_ring.hpp` and `WorldRenderer::build_lightmap_atlas`.

- **The filter.** Four bilinear reads placed between luxels, in place of one, for each style's lightmap and each of a bump-lit face's three directions. A B-spline softens as well as smooths: a light or dark spot one luxel wide keeps 4/9 of its strength at its middle.
- **Past a lightmap's edge.** The map's compiler splits floors and walls into many faces, each with its own lightmap, and the filter reads one luxel past the edge. So each lightmap in the atlas has a ring of one luxel round it:
  - From the face that goes on there, if one does: in the same plane, of the same brush model, its outline touching this one's. Its lightmap is read at the ring luxel's place, between luxels where the two grids do not line up. A style it does not have is black; its directions are taken only where the two textures lie the same way.
  - Else in a straight line from the two luxels inside it, so that the filter passes through the edge luxels, as bilinear filtering does. Displacements have only this.
- **What it leaves alone.** Props and characters (lit from samples, not lightmaps) and the [dynamic lights](#dynamic-lights), which are still blended from luxel to luxel.

Off, the ring is never read and the picture is the original's filtering. Capture runs (`--screenshot`, `--shots`) draw without it unless given `--smooth-lighting on`; `--smooth-lighting off` turns it off for any run.

**Checked:** `la_museum_1` (`--pos -500 -568 -224 --angles 0 180`): the crease where a cupboard lamp's light ends on the wall comes out as a soft falloff, and the lamp's pool round. `sp_tutorial_1` (`--pos -828 -122 50 --angles -60 0`): a post's shadow on the ground loses its diamonds. The amplified differences in `hw_hub_1`, `sm_pier_1`, `ch_temple_2` (bump-lit) and `sm_oceanhouse_1` run on across the faces' splits without a seam. Lamps' small bright pools come out a little dimmer at their middles. With the option off, `sm_diner_1`, `sm_warehouse_1` and `sm_pier_1` match the atlas without rings (at most 5 of 255 apart). The filter first turned a tutorial window sill all red: that found the [marked luxels](#marked-luxels) with light added to them, which had shown there faintly before.

Test: `tests/test_lightmap_ring.cpp`.

## Soft particles

*OpenBL's:* a particle is a flat picture, and the original draws it whole up to where the depth test cuts it, so smoke, steam and mist end on walls, floors and water in a hard line. With the Visual page's Soft Particles on (the default, saved as `mat_soft_particles`), it fades out just before them (`shaders/particle_soft.hlsl`, `render::ParticleRenderer`).

- **The stretch:** a quarter of the particle's larger side, 32 units at most (`ParticleRenderer::soft_stretch`), so that a flame near a wall keeps nearly all of itself. Eased at both ends; light and masking fade together.
- **What it fades against:** the depth of everything opaque, copied before the translucent pass (the copy [ambient occlusion](#ambient-occlusion) reads). Water is drawn after that copy, so the height of the water under each particle is looked up in the map (`water_under`), and the fade over it takes half the stretch.
- **Not faded:** particles lying on a surface, effects drawn in the view, falling rain and refracting particles; nor anything in the 3D skybox or the water's reflection.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--soft-particles on`; `--soft-particles off` turns it off for any run.

**Checked:** `hw_warrens_5`'s mist (−3250 1036 170, 3° down, yaw 0): off, each cloud ends on the water in a line; on, it thins out just above it.

## Wind

*OpenBL's:* in the original only the palm trees sway (their own idle animation). With the Visual page's Wind on (the default, saved as `mat_wind`), the other trees, grass, weeds, hanging lanterns and cables move too, outdoors. Code: `openbl/render/wind.hpp` (what moves, how strongly it blows), `shaders/wind.hlsli` (the movement).

- **What moves**, by the model's path (`wind_bend`), at the top, in a light wind: trees and pines 1.4% of their height, cypresses (`populus`) 2.5%, grass and weeds 8%, squared by height so that the foot stays put; lanterns and banners hang from their top and swing by 5% at the bottom. Trees' cut-out leaves shake a little besides. A rope's middle swings by a fiftieth of its span, 10 units at most (`rope_swing`), its ends held. Grass and weeds are mostly [detail props](#detail-props); their swing is baked per vertex.
- **Where:** outdoors (a leaf with contents 0x800, as for the rain) and in the 3D skybox. The palms are left to their animation.
- **How strongly:** a slow drift of strength and direction, up to 2.5 times as strong in full rain (`wind_at`). Gusts travel downwind, so neighbours move one after the other.
- **Not moved:** collision, baked light and lamp shadows.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--wind on`; `--wind off` turns it off for any run.

**Checked:** `ch_hub_1` (0 2000 0, 5° down, yaw 90), `hw_cemetery_1` (1300 −2300 60, 8° down, yaw −40) and `hw_hub_1` (1850 −900 100, 5° down, yaw 20), off and at 20 and 22 s: trees, grass and cables shift, trunks' feet, posts and walls do not. The main view costs the same with it on (1.30 ms a frame in the cemetery at 1600×900).

## Wet footsteps

*OpenBL's:* the original leaves no footprints and feet raise no splash. With the Visual page's Wet Footsteps on (the default, saved as `mat_wet_footsteps`), feet get wet, leave prints and splash: the player's and those of people within 900 units of the eye (not rats). Code: `openbl/game/wet_footsteps.hpp` (the rules), `openbl/render/footstep_renderer.hpp` and `shaders/footstep.hlsl` (the shapes), `update_footsteps` in the viewer.

- **Getting wet:** by stepping in water or a puddle (fully), or on ground the rain falls on (as wet as it is, 0.85 at most). Where it rains is where [wet reflections](#wet-reflections) have it; where the puddles are, `game::puddle_at`, the same noise as the shader's (change both together). With Puddles off, no foot finds one.
- **Prints:** on dry, hard ground of the map itself (not dirt, sand, grass or carpet, nor movers and props), each step leaves a print and 0.86 of the wet on the foot, down to 0.12: some 14 steps. A print dries away in 25 s, feet on their own in 60 s. None is left where heel or toe would hang over an edge. At most 256 are kept.
- **Splashes:** in puddles and in water up to the waist, a ring and up to 16 drops, more the faster the step, as bright as the light there (`sim::light_at`). In puddles the ring bends the mirrored picture too (`WetReflections::Settings::steps`). Running on wet ground throws a few drops.
- **Whose steps:** the player's are those heard (`Player::steps_taken`). People's come by the way they go: a step every 20 units and 0.28 s of their speed.
- **Sound:** the player's step in a puddle also plays the `water` surface's step, quietly. Nobody in the game hears more of it, and nothing else in the game reads any of this.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--wet-footsteps on`; `--wet-footsteps off` turns it off for any run. A run's report counts the player's steps by what they landed on.

**Checked:** `sm_pier_1`: from the spawn tunnel (2304 −1128 −504) out into the rain and backwards in again, five prints down the tunnel, left and right in turn; on the road (4200 −750 −235, yaw 180), rings and drops where the puddles are drawn. `la_plaguebearer_sewer_1` (100 2099 −150): rings on the water at each step. People's prints are checked by the tests only (`tests/test_wet_footsteps.cpp`).

<a id="realistic-glass"></a>
## Realistic glass

*OpenBL's:* the original's panes are a grey film, a third to a half opaque, over what is behind them, with a cubemap's faint reflection in it. With the Visual page's Realistic Glass on (the default, saved as `mat_realistic_glass`), the world's glass is drawn as panes. Nothing in the game's rules changes: what breaks, what can be passed and who hears it are the simulation's ([scripting/props.md](scripting/props.md#func_breakable_surf)). Code: `shaders/glass.hlsl`, `openbl/render/glass_scene.hpp` (the view's copy), `WorldRenderer`'s `pane_*`, `crack_glass` in the viewer.

**Which surfaces:** translucent world materials in `glass/`, or with `$surfaceprop glass` (not `dev/` or `decals/`), the map's own copies of them (`maps/<map>/glass/...`) included, and a broken `func_breakable_surf`'s pieces. Models' glass is drawn as before, but for the [Refract materials](#refract-glass).

**How a pane is drawn**, in the translucent pass, in the original's order:
- **Clear glass** keeps about a third of the film's opacity; opaque parts of the texture (frames, leading) stay as they are. What is behind is blended over as before, so glows and smoke beyond a pane still show.
- **Milky glass** (opacity over 0.42) also blurs what is behind it, from a copy of the view at a quarter and an eighth of its size. Shapes can still be told, as in the original.
- **Reflections** follow Fresnel's law over the pane's two faces: about 8% seen head on, nearly all at a grazing angle. They come from the view itself where a ray marched through its depth meets something (24 steps), else from the material's cubemap. A ray coming back at the eye is not looked for: the view holds only the backs of what it would meet.

**Cracks:** a hit on a pane leaves a spider web, in place of a bullet's decal: a bullet's is 7 to 11 units with a hole, a blow's 12 to 17 without. Cracks run out of the hit and wander, chords snap between them, and each piece between leans its own way, shifting what is seen through and reflected in it. The shader makes them from the hit's place and a seed. They move with a brush entity, also show on the panes left of a broken window, and go when a game is loaded. The last 64 are kept and the 12 nearest drawn.

**The copy** is made once a frame, when the first pane is reached, so a pane bending or blurring what is behind it does not show another pane there. The marched rays read the same copy.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--realistic-glass on`; `--realistic-glass off` turns it off for any run.

**Checked** (2026-12-23): `la_museum_1`'s lab window (cracked by a punch; shot, it breaks), its skylights, `la_ventruetower_2`'s office windows, `sm_pawnshop_1`'s haven windows (the rain, a bullet's hole) and `ch_fishmarket_1`'s ice. The Malkavian mansion's life tube and the tower's plastic wall were not looked at. Cost, with the lab window over much of the view at 3840 x 2160: about 0.4 ms a frame (`--no-vsync`; measure with it, or vertical sync hides the cost).

<a id="breaking-glass"></a>
### Breaking

*OpenBL's:* with Realistic Glass on, a `func_breakable_surf` breaks into real pieces instead of [the original's jagged squares](#broken-glass). The simulation's grid of panes still says which glass is gone, so what can be passed, what falls next and what is heard stay the same. Code: `openbl/game/glass_fracture.hpp`, `render::GlassDebrisRenderer` (`glass_debris.hlsl`), `glass.hlsl`'s `kPieces`, the viewer's `show_broken_window`. Tests: `tests/test_glass_fracture.cpp`.

**The pieces** (`fracture_glass`) are cut once, when the glass first breaks. Straight cracks run out from the hit, 13 at first and twice as many wherever they get 13 units apart; shorter ones cross between them. Some pieces span two rings, and about half are split corner to corner into long points. They are small round the hit and larger farther out. A piece goes with the pane its middle is in. After a load the cracks run from the middle of the hole, as the hit is not saved.

**What is left in the frame** (`BrokenWindow::framed`) is drawn as a pane is, each piece leaning a little. The cracks between pieces fade out away from the hole. Sides with nothing beyond them show a bright cut edge, uneven along its length. Pieces gone from beside the frame leave splinters in it, up to 3 units tall.

**What goes** (`GlassDebris`) flies as those same pieces, 0.3 units thick:
- The blow flings them as it does the original's shards, at up to 600 units a second.
- They fall at `sv_gravity`, bounce off the world, and come to rest flat. One that lands over an edge slides off it.
- A large piece breaks once more into 3 to 9 (`split_glass`) when it strikes something at over 160 to 320 units a second, by chance between the two: a fall of 16 to 64 units, or a wall. Dropped onto a sill, most stay whole.
- They lie for about a minute (crumbs half that), then fade over 2 seconds. At most 3,000 are kept, the oldest break going first.
- They do not touch characters, and move nothing.

**Hits on any glass** throw 14 crumbs, in place of the impact effect's flat white flecks.

**It is heard** breaking and landing: [AUDIO.md](AUDIO.md#breaking-glass).

A pane that the original drops whole (`window_pane`) is not drawn: its pieces fall instead.

**Checked** (2026-12-23), in captures: `la_museum_1`'s lab window shot and walked through, `la_ventruetower_2`'s windows shot, and the lab window with the option off, drawn as the original's. Blasts: `hw_netcafe_1`'s `window_blow` and `ch_fulab_1`'s `boom_2`. Not checked: a load with glass broken, switching the option with glass broken. Cost of the whole option with the lab window walked through and its pieces over the floor, on against off in turns with `--no-vsync`: about 0.1 ms a frame at 1920 x 1080 (four pairs), about 0.6 at 3840 x 2160 (five pairs, the machine not idle). The view is not copied for pieces out of sight.

## Dynamic lights

Short-lived points of light: those the game makes with `te->DynamicLight` (a filter, a delay, the origin, colour bytes and an exponent, a radius, how long it lasts and the radius it loses a second; a Potence hit's flash is (200, 200, 255), exponent 0, radius 500, half a second, decay 100: [scripting/disciplines.md](scripting/disciplines.md#potence)), and guns' muzzle flashes (below). Code: `openbl/render/dynamic_light.hpp` (`DynamicLights` keeps them; each frame the four nearest the eye are drawn). As the engine's `CL_AllocDlight` does, a light made with the key of one still there takes its place: every `te->DynamicLight` has the one key (`client.dll` `0x10036163`), a muzzle flash its shooter's. A light's colour is in the lightmaps' terms, byte × 2^exponent / 255 (times its light style's value over 264; the game's lights are style 0), as lightmap luxels decode. Nothing blocks a light (the original's shine through walls too); the 3D skybox gets none.

How each thing takes a light, as `engine.dll` has it. Each light's minlight, the least it lights with, is 0 for all the game's lights, so the floors below decide:

- **A world face without directional lightmaps** (`0x2006ee20`): each luxel within the radius, on either side of the face, takes colour × min(2, minlight × radius² / d²), minlight at least 1/256.
- **A world face with directional lightmaps** (`0x2006f3e0`): within the radius less the light's distance from the face's plane (r), colour × 2 × (1 − d / r), d Quake's in-plane distance (along the face's axes, the longer plus half the shorter) and 2 `mat_overbright`. The flat lightmap takes that; each direction that over how much the face's normal faces the light (at least 0.001), times how much the direction faces it. The two fall off very differently: a Potence flash 100 units along a face adds 0.08 to a plain face's light and 1.25 to a bump-mapped one's.
- On the world, a light is worked out at each luxel and blended between them as the lightmap's filtering blends its texels, so its edge is soft over a luxel as the original's is (OpenBL finds the four luxels around a pixel from its lightmap and world derivatives). It joins the luxels' light before the night vision and the lightmap's 8-bit ceiling (2^2.2), so one past the ceiling whitens the face as a bright lightmap does. (The original clamps each luxel before the filtering; OpenBL clamps the blend.)
- **Props and characters** (`0x200ab7e0`): a point light whose quadratic attenuation is 1 / (radius² × minlight), minlight at least 20/256, lit as their local lights are: divided by the attenuation, at most 1, and by how much the normal faces it. Props take it in the world through their instance rows, characters in model space beside their two local lights; nothing beyond the radius.

### Moving lights

`light_dynamic` (34 in 8 maps: the lamps of the `ch_dragon_1` and Ventrue tower elevators, the Ocean House, the warrens, the warehouse) is Source's `CDynamicLight` (`vampire.dll` factory `0x10056416`; code: `openbl/sim/light_dynamic.hpp`, the viewer's `update_moving_lights`). Its keys, as the server reads them:
- `_light`: the colour's bytes (`0x100568d7`; a fourth value is not read).
- `brightness`: the exponent, an int the client keeps as a signed byte. The maps' 100 and 75 make the colour × 2^100 and 2^75, and `la_ventruetower_1`'s "205 219 233 5" reads 205, which is −51: dark.
- `distance` (its radius), `_inner_cone` and `_cone` (degrees across), `spotlight_radius`, `style`.
- `pitch`: when not 0, the angles' pitch becomes minus it (`0x1005694d`), so −90 points down.
- `spawnflags`: 1 lights no world faces, 2 no models.
- `target` is not read: no think aims it.

It starts on (`0x10056b19`). `TurnOff` sets its flags to 3, so it lights nothing; `TurnOn` gives its spawnflags back; `Toggle` switches between the two. It goes with what it is parented to.

Each think, `client.dll`'s `C_DynamicLight::ClientThink` (`0x100ae070`) makes two dlights:
- **A light at its place**, unless it lights no models: its radius, its colour and exponent. When it is a spot (`_cone` over 0) it does not light the world. The engine then makes it a spot light of the models, along its forward, full within half its inner cone and fading out to half its outer one (`engine.dll` `0x200ab8ff`).
- **A pool where it points**, for a spot that lights the world. Its forward is traced as far as its radius against the world (`MASK_NPCWORLDSTATIC`, `0x100ae336`). Where that meets something, it makes a light on the world only, of `spotlight_radius`, its colour × (1 − how far along)² (`0x100ae3cf`). If the trace meets nothing, there is none.

At ×2^100 the elevators' pools pass the lightmap's ceiling all the way out to their radius, so the cab's floor and walls are lit full.

**Where OpenBL differs** (each one is *OpenBL's*):
- The exponent is held to 20: white all the same, and finite.
- The world and the models each take the four lights nearest the eye that light them, rather than four in all. Otherwise a lamp's light on the models, nearer the eye, would leave out its own pool on the floor.

### Muzzle flash light

A gun's shot (the player's, an NPC's, a scripted gunman's) lights what is around it for 0.05 s. The weapon's fire marks its owner `EF_MUZZLEFLASH` (`vampire.dll` `0x10238890`) unless the gun's `muzzleflash_particle` is given empty (the crossbows', the throwing star's; one not given is `MuzzleFlash_Emitter`). The owner's model then makes a light at its first attachment (`C_BaseAnimating::DoAnimationEvents`, `client.dll` `0x100933d1`): (255, 192, 64), exponent 10, radius 100 losing 2000 a second, keyed by the shooter. The player's goes to its view model in first person (`0x100a74d0`), whose first attachment is the muzzle. A character's first attachment is its mouth, so an NPC's flash (and the player's in third person) lights from the head, as the original's does. At exponent 10 the light passes the lightmap's ceiling well inside its radius: walls and bodies near a shot flash almost white, orange at its edge. None without Combat Effects (`0x100933df`, as for `te->DynamicLight`, `0x10036142`). OpenBL makes the light the frame after the shot, where the model is then posed. The original's ricochet light (`CEffectsClient::Ricochet`, `0x10044730`, gated by `muzzleflash_light` too) is not made.

## Night vision

The original's renderer has a night vision level, a whole number the client sets each frame (the slot at +0x28 of the engine's renderer as the client holds it, `engine.dll` `0x2010eb10`; `CViewRender::RenderView`, `client.dll` `0x1019dbd0`). While it is over 0 the engine builds every lightmap with it (the lightmap build, `0x2006f970`, at `0x200702e7`): once a surface's styles and dynamic lights are summed, each luxel's colour c (1 is full light) becomes

    c + (c − the mean of its three) × N / 30 + N / 500, and no less than 0

for the flat lightmap and each of a bumped surface's three. So the dark is lifted (N / 500 is light where there was none) and colours deepen. Each surface keeps the level it was built at and is built again when the level changes (`R_RenderDynamicLightmaps`, `0x20070ae0`). Nothing else reads the level: characters, props and sprites are lit as ever, so under a high level they stand dark against bright walls.

What sets it:

| What | N |
|---|---|
| Auspex at work | its level to the power 1.5, × 5, cut short: 5, 14, 25, 40, 55 |
| Protean at work, at any level | 55 (the server sets the level to 5, `vampire.dll` `0x100528af`) |
| Obfuscate's cover | + `cl_obfuscate_nightvision` (20) × how far under cover the player is ([scripting/disciplines.md](scripting/disciplines.md#obfuscate)) |

The level under the power is the player's networked `m_nightvision_level`: `Active_Auspex` kept within 0 and 5 (`vampire.dll` `0x10052845`, in the function that gives disciplines their particles).

OpenBL (`game::night_vision`; `WorldDrawSettings::night_vision`; `world.hlsl`'s `night_vision`; test: `tests/test_player_view.cpp`): the lightmaps are not built again; the world's shader applies the same sum to the light it reads from them, before the lightmap's ceiling, in every view. `--clan Malkavian --discipline Auspex,5 --capture-at 4` shows it.

*OpenBL's:* dynamic lights are added after the lightmap's light, so their colours are deepened apart (the same sum, short of the ceiling). With Auspex or Protean at work under Obfuscate's cover the original has (their level + 20) × the hidden fraction, which drops to nothing as the cover comes and goes; OpenBL adds the cover's 20 × hidden to theirs ([ORIGINAL_ISSUES.md](ORIGINAL_ISSUES.md)).

*Not built:* the renderer's daylight level beside it (slot +0x30; `m_daylight_level`, the hunters' `Active_Divine_Vision` within 0 and 5, which a player never has): over 0 it turns each luxel toward a sunlit colour by the surface's facing (`0x20070039`). At 0 or under it does nothing.

## Highlights on characters

Some powers show on the body itself with a `highlights/*_character` material drawn over the model. Blood Shield's is a `Refract` shader: the frame behind, rippled and tinted. OpenBL's character renderer has no refraction, so a highlight is two more passes over the body's opaque meshes (`CharacterRenderer::set_overlay`): one multiplying what is drawn there by a colour (Source's mod2x blend, so half the colour is passed), one adding the body's own lit colour times a second colour. The eyes are left as they are. Blood Shield uses 0.6 0 0 and 1 0 0: a dark, blood-red body that keeps its shading. It is an approximation: there are no ripples and no environment reflection. Struck, the shield's brighter `Bloodshield_Hit_character` (1.3 0 0 and 3 0 0) takes its place for a fifth of a second.

A highlight that is an ordinary material is drawn as the original draws it: the body's meshes again over themselves in that one material, whatever their own (`ForcedMaterialOverride`, then the model drawn a second time; `client.dll` `0x10092970`). `CharacterRenderer::set_material_override` does that after the body's opaque pass, with the material's own textures, self-illumination and the cube map nearest the body for an `env_cubemap`. Fortitude's blow is the one so far: `highlights/Fortitude_Hit_character`, `VertexLitGeneric` with `$selfillum` and `$envmaptint` (0.5, 0.9, 1) ([scripting/disciplines.md](scripting/disciplines.md#fortitude)). Decals on the body and what it holds are left out of that pass.

## Screen feedback

`client.dll`'s `ScreenFeedback` overlays (`CViewRender::ScreenFeedbackOverlay`, `0x1019e530`) draw the frame back over itself: Celerity's `effects/motion_blur` (no keys), Obfuscate's and Blood Shield's (with `$blur` and a `$masktexture`), Auspex's `insight_blur`. OpenBL has Celerity's ([scripting/disciplines.md](scripting/disciplines.md#celerity)): the view is drawn into a target the window's size, then combined into one of two targets taken in turn with the last combined frame shown over it, zoomed in by the overlay's expansion at each edge and at its intensity, and that is drawn onto the window under the HUD (`render::ScreenFeedback`, `shaders/feedback.hlsl`). Drawn back each frame, the trails build up and fade. Obfuscate's too: the last frame blurred (four taps at `cl_overlay_obfuscate_blur` of the screen) and shown through the `$masktexture`, times its colour at the overlay's intensity times its alpha — OpenBL's reading. Blood Shield's the same way, at its own `cl_overlay_bloodshield_scale` (0.6, no light factor) while the player's `HealthBuffer` is 1 or more, under Obfuscate's and over Celerity's (the masks are `.tth`/`.ttz` pairs: until now they failed to load and both overlays drew through white, leaving a still view unchanged); the original's `ScreenFeedback` shader is not read, nor `$contrast`, `$desaturate`, `$modintensity` and `$antitexture`.

## Bloom

*OpenBL's:* the original has no bloom (Source's HDR came after Bloodlines' engine branch; its neon and lamps are bright texels and additive sprites, nothing more). With the Visual page's Bloom on (the default, saved as `mat_bloom`), the view is drawn into a target of its own, and its bright parts glow over it (`render::Bloom`, `shaders/bloom.hlsl`):

- **The bright parts:** the view at half size (a 4 x 4 box through four bilinear taps), each only by what its brightest channel has past 0.7 (its colour kept: the colour times (max − 0.7) / max). Light-coloured surfaces, white signs and posters add little, so they do not wash out. At first it took the whole colour past 0.6, eased in by a smoothstep, at 0.8. Lit signs in `hw_hub_1` came out white, the Asp Hole's marquee unreadable.
- **Blurred** over five ever smaller targets by the dual filter: going down, the middle and four diagonal half texels; coming back up, eight taps each level, added to the larger level.
- **Added** over the window at 0.6, before the HUD, which does not glow. Under Celerity's, Obfuscate's or Blood Shield's screen feedback, the glow is made from the view and added after the feedback is shown.

Colours stay as the frame holds them (8 bits, already encoded), so the glow comes from what is near white: lit windows, lamps, neon, sprites' glows, muzzle flashes. `la_hub_1`'s street lamp and brightest windows gain a soft halo, and the frame gains 1.3 levels of 255 on average. `hw_hub_1`'s neon street gains 6 (15 before). Capture runs (`--screenshot`, `--shots`) draw without it unless given `--bloom on`; `--bloom off` turns it off for any run. With [tone mapping](#tone-mapping) the glow is made from the float view and added before the curve, at 0.4.

## Tone mapping

*OpenBL's:* the original draws into 8-bit targets of encoded colour, so whatever comes out brighter than white (lamps' fixtures under strong lightmaps, additive glows stacked on each other, lit signs) is clipped channel by channel: a lit sign or lantern turns a flat, often yellow-white patch, and the bloom's glow added over it clips again. With the Visual page's Tone Mapping on (the default, saved as `mat_tone_mapping`), the view is drawn into a float target and brought into the window's range by a curve:

- **The float view.** `rhi::Device::create_render_target` takes `RGBA16_Float`; pipelines drawing into such a target use a variant of their own (beside the per-sample-count ones), and its pixel shader is told so by specialization constant 1 (`kFloatTarget` in `shaders/color.hlsli`), so `to_gamma` does not clamp. Colour stays encoded and blending stays on encoded values, as in the original: only what passed 1 is kept now. The view goes into the float target whenever the option is on (`render::Bloom::scene`, or `render::ScreenFeedback::scene` and its frames under Celerity, Obfuscate, Blood Shield and the red). While the option is on, pipelines build their float variant as they are made (`rhi::Device::prepare_float_targets`), so the first frames do not stall.
- **The curve** (`shaders/tone.hlsli`), on linear light (encoded ^ 2.2): below 0.6 (encoded 0.79) nothing changes, so the original's look stays where it was not clipped. Past it, the brightest channel rolls off along an extended Reinhard shoulder (slope 1 at the knee, white at 6, encoded 2.26) and the colour is scaled with it, its hue kept: an orange lamp stays orange. Lights past white also ease towards white, up to 30% at 6, as film does.
- **The glow** (`render::Bloom`, `shaders/tone_map.hlsl`): added to the view before the curve, at 0.4 instead of 0.6, so it rolls off with what it glows over instead of clipping it. Its bright parts come from the float view, each pixel giving at most 0.6 past the threshold (an 8-bit view gives at most 0.3), so the glow of a light far past white keeps its colour without swamping the view. Under the screen feedback the glow goes in as the frame is presented.

Capture runs (`--screenshot`, `--shots`) draw without it unless given `--tone-mapping on`; `--tone-mapping off` turns it off for any run. The water's reflection and refraction, monitors and cubemaps stay 8-bit.

**Checked:** `hw_hub_1`'s Asp Hole street (1400 −180 −60, 22° up, yaw 165) with bloom: clipped pixels (a channel at 254 or more) go from 11% to 0.06% of the view, the sex shop's sign shows its yellow-green and its lettering instead of a white patch, and the view is 2 to 6 levels darker on average (the lit wall and signs). `ch_glaze_1`'s restaurant (0 420 73, 25° up, yaw 70): the lanterns show their red flower pattern where they were washed yellow-white, and the bar's lit shelves keep their bottles. `sm_pier_1`'s rainy deck: unchanged (nothing there passes white). Under Obfuscate in `hw_hub_1` the feedback frame is tone mapped the same way. A first version added the glow after the curve: the bright sign clipped as before (10.9% of the view), so the glow went before it.

## Ambient occlusion

*OpenBL's:* the original has none. Its lightmaps hold the bounced light the map compiler traced, but models (characters, props) are lit by ambient cubes and vertex light with nothing near them taken into account, and corners smaller than a lightmap's luxels come out flat. With the Visual page's Ambient Occlusion on (the default, saved as `mat_ambient_occlusion`), corners, creases and the ground under people and props are darkened by how much of the hemisphere over each pixel the geometry near it hides. It is worked out from the view's depth after the opaque pass (`render::AmbientOcclusion`, `shaders/ambient_occlusion.hlsl`):

- **Depth:** the view is drawn into a target whose depth is copied out as each pass that clears it ends (`rhi::RenderTarget::depth_texture`; resolved from each pixel's first sample when anti-aliased), read back to view distance through the projection.
- **Occlusion** (scalable ambient obscurance, McGuire, Mara and Luebke 2012): each pixel's surface normal from its nearer neighbours on each axis, then 16 taps on a spiral of 7 turns, turned per pixel, within 32 world units (under 3 feet; at most 96 pixels across the screen). Each tap that lies above the surface counts by the cosine of its angle to the normal, less a bias that grows with distance for depth's precision, weighted down to nothing at the radius. The sky and the view model (the nearest tenth of the depth) are left out.
- **Fade:** gone by 3000 units, or by halfway into the map's fog where that comes sooner.
- **Blur:** across, then down, 13 taps each, weighted down where the depth differs, so the per-pixel turns' noise is smoothed without bleeding over edges.
- **Over the view:** multiplied over what is opaque (the factor encoded, as the frame is), before the beams, breaking glass and everything translucent, which it leaves alone.

In `ch_glaze_1`'s restaurant the underside of the bar's top, its plinth, the step's corner and the till's base gain soft shading; in `la_hub_1` the curbs, window recesses and the foot of the walls. Capture runs (`--screenshot`, `--shots`) draw without it unless given `--ao on`; `--ao off` turns it off for any run. Under the screen feedback (Celerity, Obfuscate, Blood Shield, the red) it goes over the view the same way. Not in the water's reflection or refraction, monitors or cubemaps.

## Light shafts

*OpenBL's:* the original has none. With the Visual page's Light Shafts on (the default, saved as `mat_light_shafts`), rays stream across the screen from the lamps in view: screen-space god rays, as volumetric light scattering as a post-process does them (Mitchell, GPU Gems 3 ch. 13), from the lamps' fixtures as drawn.

- **The lamps** (`game::ShaftLights`): spot lights, and point lights with a radius of at most 384 (a bulb: the wide fill lights maps light whole streets and rooms with stand in the air with nothing to see there), whose luminance with their style is at least 300, within 3000 units, on the screen or within a quarter of its size past its edge, in the view's PVS. Up to eight at once, the stronger and nearer first (strength over the distance, at least 128); each fades in over half a second as it is picked and out as it is dropped, and a new one waits for a free slot, so none pops. A lamp's strength is the square root of its luminance over 4000, at most 1, so the street lamps (37 000 to 123 000) are no brighter than a shop's lamp and a candle (1 500) a little dimmer; its style picks it (a lamp switched off casts none) but does not drive its rays, which come from its fixture as drawn and so do not flicker.
- **The fixtures** (`render::LightShafts`, `shaders/light_shafts.hlsl`): at half the view's size, after its opaque pass, from its colour and depth. What is drawn brighter than 0.7 (its brightest channel, as encoded), within 40 world units of a lamp on the screen and from 96 units nearer to 128 farther than it (fading over the last half of each, so a big lantern seen from below, well in front of the light inside it, fades in rather than switching on and off), is the lamp's fixture: the lantern, the bulb, the window it lights. A lamp with no fixture drawn near it (a light entity hung in the air, or one behind a wall: its own light on the walls is dimmer, the sky farther) casts nothing. A pass of two pixels a lamp sums what is bright near it over 24 × 24 samples: its middle (the brighter the more, kept to 16 bits a side so it moves smoothly; between four even ceiling bulbs it falls where none lies, and the lamp casts nothing) and its light, all of it over a disc of 16 world units, so it holds steady however small the fixture is on the screen. Off the screen counts as dark.
- **The rays:** from each fixture's middle, its light down every one; none over the fixture itself. They fall off as (1 − d / reach)³, the reach 12 fixture radii on the screen, between 5% and 40% of its height, so a lantern lights the air near it, not the room. Round each fixture a fixed pattern of brighter and darker rays (value noise round the circle, 13 and 29 cells, cubed, seeded by the lamp's place in the world: the same from wherever it is seen; even within a fixture radius or so of the middle, where rays would be thinner than the pixels) breaks up the even fan an even lantern otherwise casts, which reads as haze. Lamps round one fixture (a lantern lit by two or three) cast one set, as strong as the strongest, their patterns blended by how far each has faded in and, softly, by how near their middles lie, so one fading out changes nothing at once. Only the air in front of what is drawn lights up: a pixel nearer than the lamp takes (its distance / the lamp's)² of the rays. A spot sends 35% of its rays to an eye outside its cone, all within it; fog thins a lamp's rays by its thickness at the lamp, and lamps past the screen's edge fade out. The sum is rolled off as 1 − e^−0.45x, so it never goes white, and encoded, as the frame is; scaled up and added over the view after its translucent pass, unblurred.

Under water there are none. Capture runs (`--screenshot`, `--shots`) draw without them unless given `--shafts on`; `--shafts off` turns them off for any run. Before these (2026-12-22), the option drew lit cones of air round four lamps near the view, shadowed by a cube map of the brushes per light (19cd0c5): they reached about 256 units, and lamps swapping in and out as the eye moved made them flicker, so the screen-space rays replaced them. The first screen-space rays (2b37881) came from a glow drawn round each lamp's entity, blurred: hazy, glowing where a light entity hangs with no fixture, and fanning over walls from lamps behind them, so the fixtures as drawn replaced the glow (0c53963). Those first read each ray's light along its line through the fixture, at half size; a small lantern spans a few pixels there, so its rays twinkled as the view moved, and lamps snapping in and out of a shared fixture changed its pattern: the summed light and the soft groups replaced them.

## Red vision

The frenzy's red (`CViewRender::DrawRedVision`, `client.dll` `0x1019f480`) runs after the overlays above: of motion blur, Obfuscate, Blood Shield, insight and noise the first that draws is drawn, then the red (`0x1019e000`–`0x1019e069`). It is a `ScreenFeedbackOverlay` call with `effects/redvision` at `cl_overlay_redvision_intensity` (1.0), `_blur_radius` (0.005) and `_expand` (0). The material has no keys, so it has no `$blur` for the overlay to set. Its shader, `RedVision` (`stdshader_dx8.dll` `0x10009e10`, `fxc/redvision_ps20` on ps 2.0 hardware), samples the frame once and remaps each channel. With s = c²(3 − 2c), red becomes s·(2 − r³), and green and blue become s². It is drawn with alpha 1, so in the frame's place. A grey of 0.5 turns (0.94, 0.25, 0.25), while black and white stay as they are. When `[0x104a57f0]` vfunc 0x28 fails (a hardware test, by its look) the original builds a coloured quad instead (not read further).

OpenBL applies the same colours as the screen feedback presents the frame (`ScreenFeedback::present`, `shaders/feedback.hlsl`); the view is drawn through the feedback whenever the red is on. The blur radius is not applied, since the material does not take it.

## Still to read

Eyes, the envmap and mask variants, and the compiled vertex shaders, which hold the vertex lighting.
