# OpenBL

OpenBL is an open-source, clean-room engine reimplementation that runs *Vampire: The Masquerade – Bloodlines* (2004) using the game data from your own retail, Steam or GOG copy.

The goals:

- **Faithful.** Reproduce the original game's behaviour 1:1, verified against the original executable. The few places where it plays differently on purpose are listed in [docs/GAMEPLAY_DIFFERENCES.md](docs/GAMEPLAY_DIFFERENCES.md).
- **Modern.** 64-bit, Vulkan and Direct3D 12 renderers, modern lighting.
- **Moddable without limits.** Clans, items, disciplines and other content live in open registries. Mods add new entries instead of overwriting existing ones.
- **Complete.** Restore Troika's cut multiplayer mode, including hunter abilities and a human faction.

OpenBL is an unofficial fan project. It is not affiliated with or endorsed by Paradox Interactive, Activision or Valve. It contains no game assets: you need a legitimate copy of the game.

## Status

**Phase 3: single-player parity.** The game runs on the original's data, with its scripts, dialogue, combat, disciplines and saves. What this phase still needs is a playthrough from character creation to every ending, and the parity tests passing on every map. The modding phase (Phase 4) is being built alongside and is well along; multiplayer (Phase 5) has not been started. [docs/ROADMAP.md](docs/ROADMAP.md) lists what is done and what is open, item by item.

Many parts have been checked against the original by tests, captures and reading its code, but not yet by playing through them, so expect bugs.

| Part | State |
|---|---|
| Game data formats | Complete: archives, textures, materials, models, animations, maps and rule tables, verified against the whole Steam release (all 10,909 textures, 11,052 materials, 4,255 models and 101 maps) |
| Rendering (Vulkan 1.3) | The original's look, with optional improvements that can be turned off. Open: some comparisons with the original, and the Direct3D 12 backend |
| Simulation | Entities, physics, NPCs, combat, stealth, disciplines, feeding, dialogue, quests, sound and the original's Python scripts. Open: small leftovers, the client/server split and the content registries |
| Saves | OpenBL's own; the original's can be loaded too |
| Mods | Mods made for the original, such as the Unofficial Patch, and OpenBL's own kind, which change parts of files, have settings, scripts and interface elements, and are chosen in a menu ([docs/MODS.md](docs/MODS.md)) |
| Mod editor, `VTMBModEditor` | Tables, dialogue, scripts, new content from templates, and the entities and static props of maps ([docs/MOD_EDITOR.md](docs/MOD_EDITOR.md)). Open: walls, floors and lighting |
| `openbl-cli` | Inspects, extracts and checks the game's files and mods |
| Linux | Untried |

## Building

Requirements: CMake 3.25+, Ninja, and a C++20 compiler (MSVC 19.40+, Clang 17+ or GCC 13+). Builds are 64-bit only. To run the game you need a GPU and driver with Vulkan 1.3; the Vulkan SDK is **not** required.

The first configure downloads pinned versions of the dependencies: zlib, minimp3 (public domain, MP3 voice lines), FFmpeg (LGPL, Bink movies; a prebuilt shared build on Windows, the system FFmpeg elsewhere), the CPython 2.1.3 source (PSF License; the game's scripting language, built as a static library) and doctest, plus SDL3, the Vulkan headers, volk, Vulkan Memory Allocator, GLM and glslang for the renderer. glslang is used only at build time, to compile the HLSL shaders in `shaders/` to SPIR-V. Useful options:

- `-DOPENBL_BUILD_GAME=OFF` builds only the format libraries and the CLI, without any renderer dependencies.
- `-DOPENBL_USE_SYSTEM_ZLIB=ON` links the system zlib instead of building it.
- `-DOPENBL_WITH_FFMPEG=OFF` builds without FFmpeg; the Bink intro movies then can't be played.

On Windows, open a *x64 Native Tools* prompt for Visual Studio, then run:

```sh
cmake --preset windows-debug
cmake --build --preset windows-debug
ctest --preset windows-debug
```

On Linux, use the `linux-debug` preset instead.

### Tests against real game data

Integration tests and the CLI read the game location from `OPENBL_GAME_DIR`. Point it at either the install root or its `Vampire` folder:

```powershell
$env:OPENBL_GAME_DIR = "C:\Steam\steamapps\common\Vampire The Masquerade - Bloodlines"
ctest --preset windows-debug
```

When the variable is unset, the integration tests are skipped.

## Using openbl-cli

```sh
openbl-cli fs stat                        # list mounted archives and file counts
openbl-cli fs which dlg/hollywood/isaac.dlg  # show which archive or loose file provides a path
openbl-cli fs cat python/vamputil.py      # print a file from the merged view
openbl-cli vpk extract pack103.vpk out/   # extract one archive
openbl-cli tex info materials/brick/bradwllb            # texture format, size, mips, damage
openbl-cli tex export materials/brick/bradwllb out.tga  # decode the largest mip to TGA
openbl-cli mat info brick/bradwllb                      # shader, parameters, proxies, warnings
openbl-cli mdl info character/npc/common/cop/cop        # bones, textures, meshes, triangles
openbl-cli mdl export character/npc/common/cop/cop cop.obj  # geometry to OBJ (LOD 0)
openbl-cli bsp info sm_pier_1                           # faces, props, materials, entity classes
openbl-cli bsp export sm_pier_1 pier.obj                # world geometry to OBJ
openbl-cli sim sm_hub_1 20                             # run a map's entity I/O for 20 s, printing each input
```

## Playing: VTMBRemastered

Start `VTMBRemastered` (built in `src/app/` of the build folder). It opens the main menu, with New Game, Load Game, [Mods](docs/MODS.md) and Options. It finds the game by itself if it is installed once, and otherwise asks for its folder the first time; Mods in the main menu can change it later ([docs/MODS.md](docs/MODS.md#game-folder)). Started from the desktop it writes its messages to `log.txt` in its user folder (`%APPDATA%\OpenBL\OpenBL` on Windows).

The options below are for looking at maps and for tests.

```sh
VTMBRemastered --map ch_lotus_1                        # fly through a map, starting at the player start
VTMBRemastered --map ch_lotus_1 --walk                 # play it, from there
VTMBRemastered --map sm_pier_1 --pos 3700 -700 -230 --angles -5 0 --screenshot pier.png
VTMBRemastered [--game DIR] [--map NAME] [--show TARGETNAME]... [--npc-sequence NAME] [--pose NAME=VALUE]... [--flex CONTROLLER=VALUE]... [--pos X Y Z] [--angles PITCH YAW] [--light-scale F]
              [--fov DEG] [--size WxH] [--fullbright] [--no-fog] [--no-light-styles] [--no-props] [--no-characters]
              [--screenshot out.png [--frames N]] [--time T] [--sequence N [--fps F]] [--shots FILE --out DIR] [--validation] [--no-vsync]
```

Without `--map` it shows the main menu.

Controls: hold the right mouse button to look around, **WASD** to move, **E**/**Q** (or **Space**/**Ctrl**) to go up and down, **Shift** to move faster, the mouse wheel to change speed. With `--walk` the map is played, as in the game (the mouse turns the view with no button held, **Space** jumps, **Ctrl** crouches, **Shift** walks slowly, **E** uses doors, buttons and switches and talks, the mouse wheel selects a discipline and the right button uses it, **F8** ends them, **Z** switches between first and third person, the left button readies the fists and attacks (Z then holsters them); `--third-person` starts in third person). To fly in a game there is the console's `noclip` ([docs/UI.md](docs/UI.md#cheats)). In both, **C** to copy the current view as `--pos X Y Z --angles PITCH YAW` (also printed, with a ready `--shots` line), **P** to pause the scene clock (animations, light styles, particles), **Esc** to quit. **P** does nothing while text is being typed (a computer's terminal, a save's or the new character's name). With `--map`, the window title shows the position, angles, frame rate and speed.

`--screenshot` renders N frames, saves the back buffer as a PNG, and exits. `--time` fixes the scene clock at T seconds, so animated materials and light styles render the same way every time; `--sequence N` then writes N frames, `1/F` seconds apart (default 30 fps), as `out_000.png`, `out_001.png`, …. `--fov` uses the game's convention (horizontal at a 4:3 aspect; default 75). `--shots` renders a list of camera positions to PNGs; together with `openbl-cli image compare` it is used to compare OpenBL against the original game (see [docs/PARITY.md](docs/PARITY.md)). `--show` draws a `StartHidden` brush entity anyway (like `ent_fire NAME ScriptUnhide` in the game). `--input door1,Open` sends an input to the map's entities when it starts (`TARGET,INPUT[,PARAM[,DELAY]]`, repeatable), like the game's `ent_fire`. `--validation` enables the Khronos validation layer, if it's installed (it ships with the Vulkan SDK).

## Contributing

Read [docs/LEGAL.md](docs/LEGAL.md) before contributing. Clean-room rules apply to everyone. After that, see [CONTRIBUTING.md](CONTRIBUTING.md).

## License

The engine source code is licensed under [GPLv3](LICENSE). This license covers OpenBL's code only, never the game's data.
