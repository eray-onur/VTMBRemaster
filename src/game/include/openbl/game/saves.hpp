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
    bool openbl = false; // OpenBL's own save (.oblsave), not the original's (.sav).
};

// vdata/system/MapNames_Localized.txt: map name (lowercase) -> its title.
std::map<std::string, std::string> map_titles(const vfs::GameFileSystem& files);

// Every readable save in `dir`, the newest first: the original's *.sav and
// OpenBL's *.oblsave (docs/formats/openbl_saves.md: its title, map and play
// time); those that cannot be read (empty, damaged) are left out.
std::vector<SaveSummary> list_saves(const std::filesystem::path& dir,
                                    const std::map<std::string, std::string>& titles);
// The saves of several folders together, the newest first.
std::vector<SaveSummary> list_saves(const std::vector<std::filesystem::path>& dirs,
                                    const std::map<std::string, std::string>& titles);

// The load and save menus' columns, in their order.
enum class SaveColumn { Name, Map, Elapsed, Stamp };
// Two saves in a column's order, ascending (gameui.dll's list): negative
// when `a` comes first. The time stamp is the save list's own sort function
// (0x10017e10): the newer file first. The others are vgui's default, their
// text without case (0x1002cf10, stricmp).
int compare_saves(const SaveSummary& a, const SaveSummary& b, SaveColumn column);

// A play time as the lists show it, minutes and seconds as Source writes a
// save's comment: "07:05", "125:00".
std::string elapsed_text(double seconds);
// A file name for a new OpenBL save in `dir`: Vampire-000.oblsave, the
// first number free (the original names its saves Vampire-NNN.sav).
std::filesystem::path new_save_path(const std::filesystem::path& dir);

} // namespace openbl::game
