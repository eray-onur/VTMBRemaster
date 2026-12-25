#pragma once

// Finds the mistakes in a mod before it is played (docs/MODS.md#checking-a-mod).

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace openbl::modding {

struct Finding {
    enum class Kind {
        Error,   // Something of the mod's does not work.
        Warning, // It may not do what was meant.
        Note,    // Worth knowing.
    };
    Kind kind = Kind::Error;
    std::string path;     // The mod's file, or the game's that it changes; empty for the mod itself.
    std::size_t line = 0; // Of the file; 0 if not known.
    std::string message;
    int entry = 0;        // The dialogue's line it is about; 0 if none.
};

// Checks a mod (its id, folder's name or path) over the game and the mods it
// needs. What is wrong without the mod too, as many things in the game's own
// files are, is left out. Runs the Python host for the scripts' syntax, so no
// other may be alive. Worst first; never throws for what is wrong in the mod.
std::vector<Finding> check_mod(const std::filesystem::path& game_dir, const std::filesystem::path& user_mods,
                               const std::string& mod);

} // namespace openbl::modding
