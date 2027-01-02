# Contributing to OpenBL

1. **Read [docs/LEGAL.md](docs/LEGAL.md) first.** Pull requests that violate it are closed and their history is purged.
2. Keep pull requests focused: one format, one subsystem or one fix at a time.
3. Every new file-format reader needs:
   - a spec in `docs/formats/<format>.md`, which notes which details are verified against real data and which are inferred;
   - unit tests built only from synthetic data;
   - an integration test that reads the real install through `OPENBL_GAME_DIR` and is skipped when the variable is unset.
4. Readers must never trust their input. Check every offset, size and count before using it, and report bad data with `formats::FormatError`.
5. Code style: follow `.clang-format`. The build must pass with `-DOPENBL_WARNINGS_AS_ERRORS=ON`.
6. Behaviour that differs from the original game is a bug, unless it fixes a crash, lifts a hard-coded limit, or is a difference the project's owner has agreed to ([docs/GAMEPLAY_DIFFERENCES.md](docs/GAMEPLAY_DIFFERENCES.md) lists them). Such changes need an option that restores the original behaviour where it matters.

## Repository layout

```
cmake/         Third-party dependencies (pinned and hash-checked)
src/app/       The game's program, VTMBRemastered
src/editor/    The mod editor, VTMBModEditor
src/core/      Worker threads, and how far a load has got
src/formats/   Readers and writers for game file formats (no engine dependencies; zlib only)
src/vfs/       Merged view of loose files and VPK archives
src/sim/       The server simulation: entities, entity I/O, collision, the player
src/script/    The Python script host (runs the game's scripts)
src/game/      A game being played: the session, its maps and level changes
src/modding/   What the mod editor and the mod check share: a mod's files, checked, patched and edited
src/anim/      Animation: sequences, flexes, lip-sync, cloth, bone chains, ropes
src/particles/ The particle systems' simulation
src/media/     Video playback
src/platform/  Window and input (SDL3)
src/rhi/       Rendering hardware interface and its Vulkan backend
src/render/    Renderer building blocks (texture uploads, ..., the UI's drawing)
src/ui/        The in-game UI: the HUD, the dialogue box, the menus and windows
src/audio/     Sound output
shaders/       HLSL shaders, compiled at build time
tools/         Command-line tools (openbl-cli), the renderer's test views, balance sums
tests/         doctest unit tests and integration tests
docs/          Roadmap, architecture, legal policy, how the game works, format specs, example mods
```
