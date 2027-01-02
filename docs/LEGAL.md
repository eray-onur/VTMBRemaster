# Legal policy

OpenBL survives only if its code is demonstrably our own. Bloodlines runs on an early, pre-release branch of Valve's Source engine, and Valve's source code has leaked more than once. This policy keeps the project clear of all of it.

## How the work is done

One person does all the work on OpenBL, with the help of an AI assistant. The assistant reads the original's binaries in a disassembler, writes down in `docs/` what they do, and writes OpenBL's code, often in the same session. The owner decides what is built, plays it and approves it.

So OpenBL is **not a clean-room project** in the strict sense. In a clean room one person reads the original and writes a specification, and somebody else, who has never seen the original, writes the code from it. Here nobody stands between the two. What the project keeps to instead:

- OpenBL's code is written anew, in its own structure. Nothing from the binaries is pasted or transcribed into it.
- What was read is described in prose, with the address it was read at, so that anybody can check it.
- The sources below stay forbidden, to the AI assistant as to everybody else.

## Forbidden sources

Contributors must **never view, copy or derive from** any of the following:

- The leaked Source engine code of 2003, the leaked CS:GO/TF2 code of 2020, or any other leaked Valve or Troika source code.
- The Source SDK or Source SDK 2013. Their license limits use to Source-engine products.
- Decompiled code from `vampire.exe`, `engine.dll`, `vampire.dll`, `client.dll` or any other original binary, pasted or transcribed into this repository.

If you have studied any of the leaked code, do not contribute to the subsystem it covers. If in doubt, say so in your pull request. If you used an AI assistant, say that too.

## Allowed sources

- **Observing the shipped game**: playing it, logging its behaviour, capturing frames, measuring timings, diffing save files.
- **Analysing data files** to work out their layout for interoperability, then documenting that layout in prose under `docs/formats/`.
- **Reading the original's binaries to understand behaviour**, in a disassembler too. Write what was learnt in plain language under `docs/` (what happens, not how the code is written), and write OpenBL's code from that. Neither may contain decompiled code or pseudo-code transcribed from it. Whoever reads may also write the code ([above](#how-the-work-is-done)).
- Public, independently written documentation and community tools, if their licenses allow it. Name the source in the spec.
- **FFmpeg** (LGPL 2.1 or later) decodes the Bink movies. It's linked dynamically as unmodified shared libraries, so users can replace them, which LGPL requires. Only LGPL builds may be used, never GPL-configured ones, and its licence ships with the libraries.
- **CPython 2.1.3** (PSF License, GPL-compatible from 2.1.1 on) is built from its source release as the scripting interpreter, with OpenBL's own configuration files (`cmake/python21/`). The source is downloaded at build time, not stored in this repository.
- Original Python scripts from the game's data. These are game data that the engine runs. They must not be copied into this repository.
- **Shader files shipped with the retail game** (`materials/dxshaders/*.psh` assembly, `shaders/*.vcs` compiled shaders). Like the Python scripts, they are part of the game data, so they may be read to learn how the original renders: constants, blend steps, overbright factors. Describe what they do in prose under `docs/`, never copy or transcribe them into this repository, and write OpenBL's shaders independently. (Project decision, 2026-10-07.)

## Game data

- Never commit game files or anything extracted from them. This includes test fixtures, screenshots of decoded textures used as references, and dialogue text. `.gitignore` blocks the common extensions.
- Tests build synthetic files from scratch, or read the user's own install through `OPENBL_GAME_DIR`.
- OpenBL release builds ship only the engine. They read data from a user-supplied installation.

## Names and trademarks

"Vampire: The Masquerade", "Bloodlines" and "World of Darkness" are trademarks of their respective owners. Use them only to describe compatibility ("runs Bloodlines game data"). Never use them as the name of OpenBL, its binaries or its logo.
