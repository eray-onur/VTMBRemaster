# Material proxies

Proxies are small per-frame programs listed in a material's `Proxies` block. They compute values and write them into the material's parameters: they animate textures, scroll UVs, make lights flicker, and make surfaces wet in the rain. The Steam release uses 26 kinds; [shaders.md](shaders.md) lists every kind with its keys, use counts and shaders.

**How sure this is:** the keys and how they are used come from the shipped materials. The behaviour below follows the public description of Source-engine material proxies and the names of the keys. Two timings have been confirmed against captures of the original: `LinearRamp` and `AnimatedTexture` ([PROXY_CAPTURE.md](../PROXY_CAPTURE.md)); the rest are unconfirmed. Proxies marked *Bloodlines* are not part of the stock engine; their behaviour is inferred from their names and the materials that use them.

## In OpenBL

`formats::MaterialProxies` (`openbl/formats/vmt_proxies.hpp`) holds a material's variables and runs its proxies; `MaterialSystem::update` runs every loaded material's proxies once per frame. Of the 197 shipped materials with proxies (loose and archived; map pakfiles hold more), 183 have proxies that run. The rest use only `BreakableSurface`, `Camo`, `ParticleSphereProxy`, `Shadow`, `ShadowModel`, `TextConsole` or `WaterLOD`, for which the runner does nothing. Computer screens (`TextConsole`) are drawn another way, and the original has no `WaterLOD` either ([below](#reference)).

What the renderer shows from the variables (world, props and characters; no sky material has proxies):

| Variable | Effect |
|---|---|
| frame variable of `AnimatedTexture` on `$basetexture` | base texture frame (every frame of the texture is uploaded) |
| frame variable of `AnimatedTexture` on `$normalmap` / `$bumpmap` | water normal-map frame |
| `$basetexturetransform` | texture-coordinate transform |
| `$color`, `$alpha` | colour tint (gamma-space values, converted to linear) and opacity of translucent materials |
| `$selfillumtint` | tint of the self-illuminated part |
| `$texture2transform` | transform of `UnlitTwoTexture`'s second layer (`$texture2`, multiplied with the base; world and props) |

Static values of these variables apply too, not only animated ones. In the shipped maps `UnlitTwoTexture` only appears on the camera-fed TVs (`dev/dev_tvmonitor1a`: a camera picture times rolling scanlines), whose picture the [monitors](../RENDERING.md#monitors-func_monitor--point_camera) draw; the `danetv8inch` screens use it too but no map places that model.

Not shown yet, because the features they drive do not exist: frames of texture layers other than the base and the water normal map. `GlobalWetness` takes the world's wetness ([scripting/reactions.md](../scripting/reactions.md#wetness)), which the maps' rain timers fade in and out. Sprites evaluate their materials per entity, with the camera's distance (`PlayerProximity`) and direction (`LampBeam`, `LampHalo`); elsewhere the engine inputs (player distance, speed and position) stay 0 until the game simulation provides them.

`VTMBRemastered --time T` fixes the clock, and `--sequence N --fps F` captures N frames at fixed steps, so animated materials can be compared with the original at given moments and measured over time.

## How proxies work

- **Material variables.** Every `$name` in a material is a variable. Materials also declare scratch variables purely for proxies, such as `$temp`, `$one`, `$zero` and `$a_b_noise`. That is why such names appear as "parameters" in the catalogue.
- **Inputs** (`srcVar1`, `mean`, `halfwidth`, …) are variable names. Some keys (`sineperiod`, `rate`, `scale`, `minVal`) take literal numbers.
- **Outputs** (`resultVar`) name a variable, optionally with a component index: `$color[0]` writes only the red channel, `$envmaptint[0]` only the first component.
- Proxies run in the order listed, every frame the material is drawn, so one proxy's result can feed the next. `dev_tvmonitor1a` chains `GaussianNoise`, `LessOrEqual`, `Subtract`, `Abs` and `Exponential` into a flickering TV picture.

## Reference

| Proxy | Keys | Behaviour |
|---|---|---|
| `Sine` | `resultVar`, `sinePeriod`, `sineMin`, `sineMax`, `timeOffset` | Sine wave between min and max over the period in seconds. Three materials (`fire_pallet`, `fire_palletb` and `fire_palletc`, in five `Sine` blocks) spell the key `“timeoffset”` with smart quotes, so that key is not recognised. |
| `LinearRamp` | `resultVar`, `rate`, `initialValue` | Value increasing at `rate` per second. |
| `UniformNoise` | `resultVar`, `minVal`, `maxVal` | Random value each frame. |
| `GaussianNoise` | `resultVar`, `mean`, `halfWidth` | Normally distributed random value. |
| `Add`, `Subtract`, `Multiply` | `srcVar1`, `srcVar2`, `resultVar` | Arithmetic. |
| `Abs`, `Exponential` | `srcVar1`, `resultVar` | Absolute value, e to the power. |
| `LessOrEqual` | `srcVar1`, `srcVar2`, `lessEqualVar`, `greaterVar`, `resultVar` | `resultVar = srcVar1 <= srcVar2 ? lessEqualVar : greaterVar`. |
| `AnimatedTexture` | `animatedTextureVar`, `animatedTextureFrameNumVar`, `animatedTextureFrameRate`, `animationNoWrap` | Steps the frame variable through the texture's frames at the frame rate (e.g. `$bumpframe` of an animated water normal map). |
| `TextureScroll` | `textureScrollVar`, `textureScrollRate`, `textureScrollAngle` | Builds a translation that scrolls at `rate` texture-widths per second in the given direction, written to a transform such as `$baseTextureTransform`. |
| `TextureTransform` | `translateVar`, `rotateVar`, `resultVar` | Builds a texture transform from variables. |
| `WaterLOD` | `dummy` | Nothing. One material names it, and no DLL of the game has a proxy of that name. A comment in that material, `dev_water2.vmt`, says the dummy key "has to be here, or material loading barfs". |
| `PlayerPosition`, `PlayerSpeed` | `resultVar`, `scale` | Player position or speed times `scale`. Only test materials use them. |
| `PlayerProximity` | `resultVar`, `scale` | Distance from the player to the entity, times `scale`. Used by street-light sprites (`streetlight3_proxyfade`) to fade with distance. |
| `GlobalWetness` *(Bloodlines)* | `resultVar`, `scale` | A global wetness level, presumably driven by rain, times `scale`. 45 world materials, 40 of them in the maps' own files, write it into the three components of `$envmaptint` so that surfaces get shinier when wet. |
| `LampBeam`, `LampHalo` *(Bloodlines)* | — | Write `$alpha` from z, the vertical part of the normalized camera-to-entity direction (read from `client.dll`): `LampBeam` 1 − \|z\|, `LampHalo` clamp((\|z\| − 0.25) × 1.35, 0, 1). |
| `TextConsole` *(Bloodlines)* | — | Computer screens (`models/scenery/furniture/computer/screen`): the entity's terminal, painted into a texture that takes the base texture's place ([scripting/computers.md](../scripting/computers.md#the-screen)). Done by `PropRenderer::set_screen`, not by the proxy runner. |
| `Camo` | `camoPatternTexture`, `camoBoundingBoxMin/Max`, `surfaceprop` | A camouflage effect inherited from the engine; one development material. |
| `BreakableSurface` | — | Breakable glass: selects the cracked texture state. |
| `Shadow`, `ShadowModel` | — | Engine render-to-texture shadows. |
| `ParticleSphereProxy` | `direction` | Lighting direction for particle spheres. |
