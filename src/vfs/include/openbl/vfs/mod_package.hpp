#pragma once

// A mod in one file to share (docs/MODS.md#sharing-a-mod): a plain .zip with
// the mod's folder in it, which also works unpacked by hand.

#include "openbl/vfs/mods.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace openbl::vfs {

struct PackedMod {
    std::filesystem::path file;
    std::size_t files = 0;
    std::uintmax_t bytes = 0, packed = 0; // The files', and the package's.
    std::vector<std::string> left_out;    // Paths in the mod's folder: programs, archives, what other programs leave behind.
};
// Packs a mod's folder, but for the files of `without` (paths in it, as
// written there). Two packages of the same files are the same. Throws
// formats::FormatError; nothing is left at `out` then but what was there.
PackedMod pack_mod(const std::filesystem::path& dir, const std::filesystem::path& out,
                   const std::vector<std::string>& without = {});

// A .zip with one mod or more in it, wherever in it they are: folders with a
// manifest or with game content, as people have packed mods for the original.
struct ModPackage {
    struct Mod {
        ModInfo info;       // `dir`: the folder it is to have in mods/, by name.
        std::string prefix; // In the .zip; empty or ending in '/'.
        std::size_t files = 0;
        std::uintmax_t bytes = 0;
    };
    std::filesystem::path file;
    std::vector<Mod> mods;
};
// Throws formats::FormatError: no .zip, no mod in it, one that cannot be used.
ModPackage open_mod_package(const std::filesystem::path& file);

// The mods it would take the place of, those of the same ids in the user's
// folder. Throws formats::FormatError if one is in the game's own folder.
std::vector<ModInfo> replaced_by(const ModPackage& package, const std::filesystem::path& game_dir,
                                 const std::filesystem::path& user_dir);

struct InstalledMods {
    std::vector<ModInfo> mods;
    std::vector<std::filesystem::path> kept; // Where those replaced were moved to.
};
// Unpacks it into the user folder's mods/. All of it is unpacked elsewhere
// first, so what is there stays as it was if something is wrong; a mod it
// takes the place of is moved to mods_replaced/, never deleted. Throws
// formats::FormatError.
InstalledMods install_mod_package(const ModPackage& package, const std::filesystem::path& game_dir,
                                  const std::filesystem::path& user_dir);

} // namespace openbl::vfs
