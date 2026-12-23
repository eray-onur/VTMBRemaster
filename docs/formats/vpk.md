# VPK archives (`packNNN.vpk`)

Troika's own archive format. It is **unrelated** to the later Valve VPK format (`*_dir.vpk`) despite sharing the extension.

Implementation: `src/formats/vpk.cpp`.

## Layout

All integers are little-endian `u32` unless noted otherwise.

```
[file data ...]                 concatenated, uncompressed, no padding or alignment
[directory]                     entry_count entries, starting at directory_offset
[footer, 9 bytes]
    u32 entry_count
    u32 directory_offset
    u8  kind                    0 = data archive, 1 = directory index
```

Each directory entry:

```
u32  name_length
char name[name_length]          not NUL-terminated
u32  data_offset                absolute offset in this file
u32  data_size
```

The directory runs from `directory_offset` to exactly the start of the footer. An empty archive is just the 9-byte footer.

## Directory-index archives (kind = 1)

`pack010.vpk` in the Steam release has `kind = 1` and `directory_offset = 0`. It holds 3,568 entries, all with offset 0 and size 0. Each name is a **directory** path (`cfg`, `dlg/chinatown`, `vdata/items`, …), and none of the names is a file in any other archive. The game presumably uses it to enumerate directories without scanning every archive. OpenBL treats it as a source of directory listings only.

## Observations from the Steam release

These were verified by parsing every archive of the Steam version.

| Archive | Entries | Notes |
|---|---|---|
| pack000–pack009 | 1,646 – 14,105 each | ~210 MB each, except pack009 (~150 MB) |
| pack010 | 3,568 | directory index |
| pack100, pack102 | 0 | 9-byte empty archives |
| pack101 | 6,277 | |
| pack103 | 7 | patch: dialogue and `vdata` files that also exist in pack101 |

- All names are lowercase ASCII with `/` separators. There are no leading slashes and no NUL terminators.
- Data is stored uncompressed (for example, `.wav` entries start with `RIFF`).
- The 67,476 file entries resolve to 67,469 unique paths. All 7 duplicates are pack101 files that pack103 also provides.
- 5,312 loose files exist under `Vampire/`. In the stock install, none of them collides with a packed path.

## Override order

Read from `FileSystem_Stdio.dll`, `launcher.dll` and `engine.dll` (version 1.2); not checked by running the original on altered packs.

The file system keeps one list of folders and packs. Everything is added at its end, and opening a file walks it from the start and takes the first hit (`0x10003087`).

1. **The mod's folder**, if the game was started with `-game NAME`: the launcher adds it before the game's (`launcher.dll` `0x10002540`), and makes it the folder the game writes to. One `-game` folder is all there is. A folder already on the list is not added again.
2. **`Vampire`.**

Each folder is followed by its packs (`0x10001ec0`), so **loose files beat the same folder's packs**, and anything of the mod's beats anything of the game's. The packs come in two ranges (`0x10001ee0`): numbers are counted up **from 000 until one is missing** and added from the highest down, then the same **from 100**. So:

- Within a range the higher number wins: pack103's patched files replace pack101's.
- **000 and up beat 100 and up.** The shipped data does not show it: no file is in both ranges.
- **A pack past a gap is never opened**: with 100 to 103 in place, a `pack105.vpk` or `pack200.vpk` is ignored.
- The names are `pack%.3d.vpk`: `pack5.vpk` is not a pack.

`vfs::GameFileSystem` does the same, and lists the packs it leaves out (`skipped_packs`).

## Mod folders

The Unofficial Patch and other mods come as a folder beside `Vampire`, started with `-game`. The community's mod loader (a replacement `Vampire.exe`, whose source comes with the patch) adds to the engine's own layering:

| Mod loader | OpenBL |
|---|---|
| `Vampire/save/` and `Vampire/cfg/config.cfg` are hidden from a mod | The same; with several mods, only the last one's are seen |
| `sys.moddir` names the mod's folder (`Vampire` without one); its guide tells mods to `from sys import moddir` | The same |
| Python's search path has the mod's `python/` before the game's | Imports go through the layered file system |
| Intro movies come from the mod if it has them | The same, through the file system |
| `.vtm` and `.asi` plugins in `Bin/loader`, and a mod's own `dlls/` and `cl_dlls/` | **Not run**: they are 32-bit code patching the original's program. They are listed when a mod is mounted (`native_code`) |
| `loader.ini` and `localization.ini`, the game's or a mod's `cfg/` | Not read |

The viewer takes `--mod NAME`, and `openbl-cli` the `OPENBL_MODS` variable. Both take several, the last on top, which the original cannot do. `openbl-cli fs mods` lists an install's mod folders.

## Writer

`write_vpk` produces exactly the layout above. It writes the data blobs in directory order. For pack010, pack100 and pack103, rewriting their entries in the same order reproduces the original file byte for byte. pack101 does not round-trip this way, because its data blobs are stored in a different order from its directory entries. Readers must not assume that data follows directory order.
