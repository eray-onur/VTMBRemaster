#pragma once

// The saved games in a folder, as the load menu lists them (gameui.dll's
// CLoadGameDialog; docs/UI.md#load-game).

#include "openbl/vfs/game_filesystem.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace openbl::game {

struct SaveSummary {
    std::filesystem::path path;
    std::string name;    // "Saved Game": the save's userName ("Auto Save", "Quick Save" or the player's).
    std::string map;     // "Map": the map's title (MapNames_Localized.txt), else its name.
    std::string elapsed; // "Elapsed Time": the play time at the end of the save's comment ("01:36").
    std::string stamp;   // "Time Stamp": when the file was written, "Mon Oct 12 16:06:19 2026".
    std::filesystem::file_time_type written;
};

// vdata/system/MapNames_Localized.txt: map name (lowercase) -> its title.
std::map<std::string, std::string> map_titles(const vfs::GameFileSystem& files);

// Every readable *.sav in `dir`, the newest first; those that cannot be read
// (empty, damaged) are left out.
std::vector<SaveSummary> list_saves(const std::filesystem::path& dir,
                                    const std::map<std::string, std::string>& titles);

} // namespace openbl::game
