# Architecture

This document records decisions that are expensive to change later. Smaller decisions belong in the code.

## Layers

```
 game          rules, registries, Python script host, dialogue
 ─────────────────────────────────────────────────────────────
 server sim    authoritative entities, physics, AI     client: prediction, rendering, audio, UI
 ─────────────────────────────────────────────────────────────
 vfs           merged view of loose files, packs and mods
 formats       pure readers/writers, no engine dependencies
 platform      window, input, threads, file I/O
```

`formats` stays free of engine dependencies so that it can serve tools, tests and future editors.

## Decisions

### 1. Single-player is a local server

The game simulation runs as an authoritative server, and the client talks to it through the same replication interface in single-player as in multiplayer. Cut multiplayer is a Phase 5 feature, but adding this split later would mean rewriting every entity, so it exists from Phase 2 onward.

**Current shape.** The server is `sim::World` (`src/sim`): an entity per map entity, a clock, and the entity I/O queue; classes register by classname, the rest stay inert. The client never reads entity state from the map once the server runs: after each step it takes, per map entity, a `render::EntityState` (hidden, skin, and how far it has moved from its map pose, its parents' motion included), the area portals' states and the switchable light styles, and hands them to the renderers (`set_entity_states`, `WorldDrawSettings::style_values`, `update_lighting`). Named brush entities have batches of their own so they can be hidden. Today both sides share a process and the state is copied when `World::revision()` changes; the copy is where replication will go. `openbl-cli sim MAP [seconds]` prints the I/O as it runs.

### 2. Content lives in open registries

The original game stores clans, disciplines, feats and item types in fixed tables. OpenBL replaces each table with a registry:

- Entries are keyed by string IDs (for example `clan.brujah`), not by fixed numeric indices.
- The original game's content is the base data set, loaded the same way a mod would be loaded.
- Mods add new entries, or patch specific fields of existing entries, without replacing whole files.
- Where the original data, scripts or save files use numeric IDs, a compatibility map translates them, so the original Python scripts and saves keep working unchanged.

### 3. The original scripts run unmodified

Bloodlines' game logic is largely written in Python and ships in the game data. OpenBL hosts these scripts and reimplements the module API that the original engine exposes to them. It does not rewrite their logic. The host's API surface is documented under `docs/scripting/` as it is reverse-engineered by observing the game.

The interpreter is **Python 2.1, the version the game embeds** (its compiled scripts carry magic 60202), built from CPython 2.1.3's source for today's 64-bit compilers; the PSF licence of 2.1.1 and later is GPL-compatible. The game's own `vampire_python21.dll` cannot be used: it is 32-bit and an original binary. Running the same version means the scripts, the Python state pickled in saves and statements in entity outputs and dialogue behave exactly as in the original, with no translation layer. The simulation hands statements to the host through `sim::ScriptHost`, so the host can be built and replaced on its own.

The game layer (`src/game`) holds a game being played: `game::Session` owns the rules, the script host and every visited map's world, and carries out level changes, moving the player with their character from one world to the next. A map the player returns to is the world they left, as the original keeps each visited map's state.

The NPCs' game systems (fights, reactions, the cops, the sequences they play) tick once a frame on the world's clock, whether the player walks, talks or has a screen up, as the original's server runs on through conversations. The clock is slowed by Celerity and stops while the game is paused. (With the client/server split, Celerity moves to the original's: a rate on each character, and a world time scale the server sets in single-player only; see the ROADMAP.) The NPC talked to, and one held by the player (fed on, grappled, under a power), take no part in reactions meanwhile.

**Current shape.** `cmake/Python21.cmake` builds the interpreter as a static library with OpenBL's own `config.h` and module table: no threads, no dynamic loading, no modules that reach the operating system. `script::PythonHost` (`src/script`) embeds it, one per process for the whole session as in the original. It imports modules through the game's file system (so packs and mods layer as for every other asset), provides the engine's `vampire` module and `G`, and acts on the `sim::World` it is bound to. [scripting/README.md](scripting/README.md) records the API and what is implemented of it.

### 4. Rendering goes through an RHI

The renderer talks to a thin rendering hardware interface (RHI) with two backends: Vulkan (Windows and Linux) and Direct3D 12 (Windows). The original look is reproduced first. Modern lighting is added as optional render paths, never by changing the defaults.

**Current shape** (`src/rhi/include/openbl/rhi/rhi.hpp`):

- **Objects:** buffers, textures, samplers, pipelines, bind groups and one command list per frame.
- **Resource layout:** every pipeline uses the same one. Set 0 holds a sampler at binding 0 and N textures at bindings 1..N. That maps to a Vulkan descriptor set or a D3D12 descriptor table.
- **Per-draw data:** small values go in push constants (root constants in D3D12). Larger blocks, such as bone matrices, go through `CommandList::set_shader_data`. It copies them into a per-frame upload buffer and binds them as a read-only structured buffer at set/space 1, binding 0, using a dynamic offset (a root SRV in D3D12). It returns a `ShaderDataRef`, and `bind_shader_data` binds that block again later in the frame without copying it, so renderers whose translucent items are drawn interleaved upload their tables once.
- **Shaders are written in HLSL** (`shaders/`). glslang compiles them to SPIR-V at build time; DXC will produce DXIL for D3D12 from the same source.
- **Vulkan 1.3 backend:** dynamic rendering, synchronization2, two frames in flight, and memory through VMA. Resources are destroyed only once the GPU has finished every frame that might use them.
- **Captures:** `request_capture()` and `take_capture()` read back the frame, which the parity tests will build on.

### 5. Game paths are canonical

All game paths are normalized: lowercase, `/` separators (`formats::normalize_game_path`). This matches the shipped archives, and makes lookups behave the same on case-sensitive filesystems.

### 6. File priority

From highest priority to lowest: mods (Phase 4), then loose files in `Vampire/`, then `packNNN.vpk` archives with higher numbers first. See [formats/vpk.md](formats/vpk.md) for the evidence.

### 7. Threading

Most per-frame work splits cleanly by instance. **In place:** characters' poses and particle effects' steps run on a small pool of worker threads beside the main one (`core::JobPool::shared()`: one per hardware thread but the main one's, at most 7; `OPENBL_WORKERS=N` sets the count, and 0 runs everything on the main thread as before).

- **Characters** (`CharacterRenderer::update`) go in three passes. First, in order: which are seen, their shadows (made on the main thread, which has the device) and what each plays. Then each one's pose on the workers: its sequences sampled, its bones placed and its skinning matrices made. Then, in order again, what follows from the poses: weapons in their holders' hands (a holder comes before what it holds), the changes of shape (a double after its original), animation events, lighting, faces and cloth.
- **Particle effects** (`ParticleRenderer::update`) each step on their own: their own particles and random numbers, and the map they collide with is only read. The decals colliding particles make wait in their effect's list and are put on once all have stepped, in the effects' order.
- **Checked** by doing each pose and step again on the main thread and comparing them bit for bit: 231,000 poses (16 million bones) and 149,000 effect steps on the three hubs, `sp_ninesintro` and `hw_ash_sewer_1`'s wall blown in, with no difference. Comparing the pictures of two runs cannot show it on the hubs: pedestrians spawn differently from run to run even on one thread.
- **A map's loading** (the viewer's map scene) reads ahead on every thread. Before the renderers are made, `render::map_material_names` lists the materials they will load: the faces', each model's in every skin, the sprites', ropes' and decals'. It parses the models on the way, and the animation models they include, into the shared cache. `MaterialSystem::prefetch` then reads those materials, the ones they name (water's bottom, a decal's model variant) and their textures, assembled and parsed. The renderers still ask for them in their own order, so materials are made, and their proxies seeded, as before; what nobody asked for is dropped once the scene is made.
- **Map loading, in each renderer:** the props' light and the ropes' are traced one instance or rope at a time on the workers, with each rope's chain settled there too. The world's and the props' decals find their places one decal at a time there. The props' and the characters' models have their vertices and indices built there, one model at a time (`PropRenderer::prepare_models`, `CharacterRenderer::prepare_models`), and the prefetched textures are decoded there too, those the GPU cannot take as stored (`render::prepare_vtf`). Whatever follows (counts, batches, buffers, materials, the decals made) is kept in the map's order on the main thread.
- **Map loading, on the GPU:** the scene's buffers and textures are not waited for one by one (`rhi::UploadBatch`). Their transfers are recorded into one command buffer, submitted every 4 MB of sources so the GPU copies while the rest is made, and waited for once at the end, or every 64 MB. No transfer queue: the copies already run beside the loading, and the final wait took under a millisecond; what had cost time was the submits, one for each of `la_hub_1`'s 1,535 buffers and textures (55 µs each).
- **Checked** on six maps (the three hubs, `sm_pier_1`, `sp_tutorial_1`, `sm_apartment_1`): their pictures match the old build's pixel for pixel. Their error logs and renderer counts match line for line. Each map was made 3-4 times faster.

Planned next, in this order:

1. **Render passes recorded in parallel:** monitors, water reflection and refraction, the 3D skybox and the main view each record their own command buffer. The RHI then needs per-thread command pools and per-thread shader-data memory.
2. **Simulation and rendering overlapped** (Phase 2): the local server (decision 1) ticks on its own thread while the client renders the previous state.

Constraints:

- Python scripts run on the simulation thread only, because of the interpreter lock.
- Results must not depend on thread scheduling (particle seeds, update order), for parity tests and multiplayer.
- Keep per-instance update code free of shared mutable state, so it can run in parallel without a rewrite.
- Moving skinning and cloth to GPU compute removes more work than threading spreads.

### 8. OpenBL saves in its own format

OpenBL writes its own saves, a versioned text tree of what it simulates (every visited map's entities, the player and character, the scripts' `G`, the event queue), and loads both those and the original's `.sav` files. Writing the original's format would need every saved field of every entity class in the engine's own layout (some 245,000 fields across three test saves), most of which OpenBL does not model yet, so it would stay partial for a long time; its own format is complete for what OpenBL has. Each entity class saves and loads its own state, so new behaviour adds its fields where it is written. See [formats/openbl_saves.md](formats/openbl_saves.md).

### 9. A frame's time is measured, not guessed

A capture run of the viewer (`--capture-at T --screenshot F`) prints how many frames it drew and how long each named part of a frame took on average (`Profile` in the viewer: the session's step, the NPCs' systems one by one, the sounds, the drawing). That says which part is slow; a stack sampler on the running viewer says why.

The downtown hub (`la_hub_1`: 2264 entities, 64 characters, 60 sounds) ran at 30 frames a second where the Santa Monica hub ran at 70, with drawing only 3 ms of its 33. What it was spending the rest on, and the rules that came of it:

- **Nothing per entity behind a name.** Every sweep through the world asked every NPC whether it was dead, which is two stats found by name in a map ordered without case, each comparison going through the C library's `tolower`. Now the sweep is tried first and only an NPC in its way is asked; and names are folded as ASCII (`sim::iequals`, `sim::ILess`), which is all the game's are.
- **The cheap test first.** A trigger asked its filter about every moving NPC (finding the filter by name among all the entities) before looking whether the NPC was inside it; the use ray asked every entity what it was (keys read by name) before looking whether it was anywhere near. Both now look first.
- **Looks at the pace of thought.** A walking NPC swept its hull to its goal, to the node after next and at the door ahead on every frame, sounding the floor every 32 units of each. It now looks ten times a second, as its AI thinks, each NPC at its own moment, and walks on between looks (`game::npc_walk_to`).
- **Sounds:** two are traced for walls each frame, in turn, as the engine does, and one too far to hear is not traced ([AUDIO.md](AUDIO.md#occlusion)); before, every sound was traced every 0.15 s, all in the same frame.
- **The GPU is not waited for in a frame.** Making a buffer or texture while a frame is recorded only submits its transfer, which the queue runs before the frame's own commands; the staging memory goes when that frame is done (`VulkanDevice::submit_upload`). Before, each such making stopped the game until the GPU had done it, and a character's shadow is made again every 16 units it walks. A shadow is also only made again for a character the view could see.

After these the hub runs at about 90 frames a second on the same machine (an RTX 4060 laptop, 1280x720).

- **The release build inlines.** CMake's RelWithDebInfo gives MSVC `/Ob1`, which inlines only functions marked inline, so `std::min`, `std::max` (a list's especially) and small helpers stayed calls in every hot loop: one loop over 19,000 texels took 828 µs with `std::min({...})` and 47 µs with plain comparisons. The top `CMakeLists.txt` swaps it for `/Ob2`, as Release has. Over two rounds each at 1600x900 with no vsync, frames got 10% shorter on fixed views of `la_hub_1` and `ch_hub_1` (8.69 → 7.83 ms, 9.10 → 8.24 ms) and 13% shorter walking `ch_hub_1` (14.03 → 12.27 ms); the pictures were the same but for one pixel one level apart. Inlined functions no longer show in the stack sampler's stacks: their time is their caller's.
- **Still nothing per entity behind a name, nor a cast.** Three sweeps were still paying for each of the 2264 entities. An NPC's `think_disabled`, asked first, scanned all of an entity's keyvalues to find it missing; it is now read once until they change. Loops after one class (NPCs, beams, particle emitters, steam jets) asked every entity with `dynamic_cast`; they now take `World::ids_of<T>()`, a list that grows with the table, since an entity never changes class. And the discipline effects ask every NPC's sheet for each active discipline every frame, in a map ordered without case; the sheet is now hashed (`sim::IHash`), and saves still write it in order. Over three rounds each, frames got 13-25% shorter: fixed views 6.63 → 5.79 ms on `la_hub_1` and 7.09 → 6.09 ms on `ch_hub_1`, walking 10.36 → 7.77 and 11.37 → 8.72 ms (medians), the fixed views' pictures identical.
- **A sheet in one place.** Hashed, an NPC's 200-odd stats were still scattered over the heap, and each read missed the cache two or three times. A character now keeps its stats in one array, in the rules' order (`Rules::StatLayout`, one name table shared by every character made from those rules; a stat the rules lack goes in a small table of its own). The voices also asked every entity for its sheet before asking whether it speaks. The layout also records where Health, Max_Health and the active disciplines sit, so `dead()` and the discipline effects read them without hashing a name, and a character with no discipline active is passed over at once (fixed views 4.78 → 4.40 and 5.56 → 5.35 ms, walking 6.80 → 6.26 and 8.34 → 8.04 ms). Over three rounds each, frames got another 7-15% shorter: fixed views 5.93 → 5.06 and 6.32 → 5.83 ms, walking 8.32 → 7.72 and 9.63 → 8.66 ms, the fixed views' pictures identical.
- **An order kept while the eye stays.** The translucent draw order (`formats::BspDrawOrder`) walked every node of the world's tree twice a frame, once for the 3-D skybox and once for the view, through one shared order, so neither was ever kept. Each now has its own, walked again only when its eye moves, over the nodes packed with their planes and without recursion. On `la_hub_1` frames got 4-6% shorter (fixed view 4.86 → 4.67 ms, walking 7.43 → 6.95 ms); on `ch_hub_1` the change was within noise.
- **A trace looks only near its sweep.** `World::trace` tested every solid brush entity and prop, reading each one's pose, on every trace (about 110 a frame walking `la_hub_1`). They are now filed in a grid over the map's x and y (256-unit cells) by the sphere the trace tests each with, and a trace takes those filed where its sweep goes, in the order it took them before; a sweep across more than 64 cells still takes them all. An entity tells the grid when it may have moved (`Entity::note_pose`, from `set_motion` and every keyvalue change), and the grid is laid out again when the solid lists or a parent change (`World::lay_out_solids`). A new way of moving a solid entity must go through one of those, or traces will miss it where it went. Checked against the old loop over 1.5 million traces on three hubs, with no difference; walking frames got 5-6% shorter on `hw_hub_1`, 3% on `ch_hub_1` and 1-2% on `la_hub_1`. What is left of a trace's time is the world's own brushes (`Collision::trace_node`, `trace_brush`) and the NPCs' boxes.
- **A trace reads each brush side and tree node in one place.** `Collision` keeps the brushes' sides and the world's nodes each with its plane beside it, and each brush's side range with its bounds, so a trace no longer goes from a side or node to the map's plane list. Checked against the old walk over 6 million traces on four maps, with no difference. Timed with the old and new walks taking turns going first, a trace takes about 7% less; at about 60,000 traces a second walking `la_hub_1` that is under 1% of a frame, below what frame times show. What a trace costs now is how many there are, not each one.
- **The water's two views are drawn only for water the eye can see, and share what they can with the main view.** The reflection and refraction were drawn whenever a water plane's bounds were in the frustum, so at the `hw_hub_1` start a pool hidden behind the Red Spot cost two scene draws a frame (2.4 ms against the main view's 1.4), and Chinatown's hidden water did the same. A water plane now also needs one of the clusters its faces lie in to be in the main view's PVS (`WaterPlane::clusters`), as the original looks only at water leaves in its PVS ([RENDERING.md](RENDERING.md#water-water)). Where the water does show, each particle effect's particles are made once a frame and copied into each view (`ParticleRenderer::Emitter::made`, dropped by `update` and every setter), and the reflection has its own translucent draw orders, since its mirrored eye made the shared ones start over in every view. Pictures are unchanged at the hub stills, the `hw_hub_1` start and three water views (`ch_lotus_1`'s pool from above and level, under water in `hw_warrens_4`), where the water passes got 16-52% cheaper; reused particles matched freshly made ones over 160,000 reuses. Frames (medians of 3, in-binary A/B): `hw_hub_1` walking 10.84 -> 6.78 ms and still 6.53 -> 4.03; `ch_hub_1` walking 7.92 -> 5.34 and still 5.69 -> 3.64; `la_hub_1`, without water, unchanged. Measuring `hw_hub_1` needs the Sweeper out of the way: three seconds after the map loads he starts a conversation (`sweeperPlacement` in the Hollywood script), and timings before this measured that conversation, not walking.
- **Characters and particle effects on more than one core** (decision 7). Over three rounds each (medians, in one binary with the workers on and off), posing the characters took 0.34-0.52 ms a frame on the hubs where it took 0.51-0.77, and `hw_hub_1`'s lights, particles and fades (its rain) 0.33-0.37 ms where they took 0.74-0.78. Frames got 4-12% shorter: walking 7.16 -> 6.34 ms on `hw_hub_1`, about 5.3 -> 4.83 on `ch_hub_1` and 6.56 -> 6.18 on `la_hub_1`; fixed views 4.05 -> 3.72, 3.42 -> 3.24 and 4.56 -> 4.37.
- **A model is parsed once.** The renderers, NPC actions, the melee moves, the player's paces, the weapon stances, the feeding animations and the world each parsed the models they needed, and most kept their own copies. The player's model and the large animation models it includes were parsed four or five times on a map's first frame. They now all ask `vfs::GameFileSystem::model`, which parses a model once and shares it (thread-safe; a map's own pakfile models are still parsed by `render::AssetSource`). After a level change, once the new map's first frame has run, the models only the last map used are let go (`trim_models`). Measured at the `la_hub_1` start (walking, warm file cache), the first frame took 99 ms where it took 459 ms, and the second 23 ms where it took 72 ms. Equipping the starting weapon went from 121 ms to 1 ms, the feeding animations from 56 to 2, and the NPCs' idle stances from 87 to 3. The load took as long as before, and fixed-view pictures were identical. `OPENBL_FRAME_PROFILE=N` prints a run's first N frames, and the first N after each level change, with the profile's parts over a millisecond.
- **A map loads on every core** (decision 7). `la_hub_1`'s map scene took 3.53 s to make, timed section by section. It waited for the GPU after every texture and buffer (0.6 s together). It read and decompressed its 906 textures one after another (1.35 s). Each of its ropes settled its chain over 3000 steps (0.25 s), and the props' light traces and the decals' projections took 0.16 and 0.19 s. With uploads waited for once it took 2.93 s, with materials, textures and models read ahead on eight threads 1.71 s, and with the traces, the ropes and the decals on the workers too 0.95 s, the picture and the log unchanged. Then the models' vertex data and the textures' decoding went to the workers, and the uploads into one command buffer: against that build, the six maps loaded in 0.82 s where they took 0.96 (`la_hub_1`), 0.60 for 0.70 (`hw_hub_1`), 0.62 for 0.72 (`ch_hub_1`), 0.33 for 0.36 (`sm_pier_1`), 0.38 for 0.45 (`sp_tutorial_1`) and 0.16 for 0.18 (`sm_apartment_1`), pixel for pixel the same. The vertex data alone gained little: with its upload, a model's making was mostly the submit. What is left of `la_hub_1`'s 0.82 s: reading ahead (0.32 s, its names 0.1 of it), the world's faces grouped and built (0.23 s, one thread), props and characters (0.1 s each: their buffers, materials and textures made in order), ropes (0.05 s).
- **The frame is bound by the CPU.** Culling more of what the GPU draws does not shorten it: occlusion culling was tried and made frames longer ([RENDERING.md](RENDERING.md#occlusion-culling-tried-shelved)).
