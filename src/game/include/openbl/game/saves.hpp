#pragma once

// The saved games in a folder, as the load menu lists them (gameui.dll's
// CLoadGameDialog; docs/UI.md#load-game).

#include "openbl/formats/keyvalues.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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
    bool mods_known = false; // It says which mods it was made with (OpenBL's, since 2026-12-24).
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

// Those a game with a mod set of its own can load: `dirs`', and of
// `shared`'s, where all were kept before the sets, those that do not say
// their mods, as they may be this set's.
std::vector<SaveSummary> list_saves(const std::vector<std::filesystem::path>& dirs, const std::filesystem::path& shared,
                                    const std::map<std::string, std::string>& titles);

// How the mods played differ from those an OpenBL save was made with, a line
// each; none if they are the same or the save does not say.
std::vector<std::string> saved_mod_changes(const formats::KvNode& save, const std::vector<vfs::ModInfo>& now);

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

// When an autosave may be written (engine.dll's "autosave" command,
// 0x20099010; docs/formats/openbl_saves.md#autosaves): not within
// autosave_time_delay seconds of the last save of any kind. The time is the
// program's, which goes on through maps and loaded games.
class AutosaveClock {
public:
    static constexpr float kDelay = 300.0f; // autosave_time_delay.
    bool due(double now, float delay = kDelay) const { return !saved_ || now > *saved_ + delay; }
    void saved(double now) { saved_ = now; }

private:
    std::optional<double> saved_;
};
// Makes room for a new NAME.oblsave in `dir`: the one there becomes
// NAME01, that one NAME02 and so on up to `keep`, whose own is gone
// (engine.dll 0x200956e0, which keeps nine).
void roll_saves(const std::filesystem::path& dir, const std::string& name, int keep = 9);

// What the player is in that keeps the game from being saved
// (docs/formats/openbl_saves.md#when-it-cannot-be-saved).
struct PlayerHeld {
    bool talking = false;   // A conversation.
    bool grappling = false; // A feed, a stealth kill, a zombie's grab.
    bool in_use = false;    // Something in use: a lock, a computer, a sign, a bomb site, a dance floor.
    bool frenzying = false;
    bool cutscene = false;  // The view given to a map's camera, or a controller NPC in the player's place.
    bool window = false;    // A shop or a loot window.
    bool dead = false;
};
// Why it cannot be saved: the infobar type that says so, and its line in
// strings.txt's Infobar_Strings.
struct SaveRefusal {
    std::string_view type;
    int text = 0;
};
// The first reason in the original's order (vampire.dll 0x10174f80);
// nullopt: the game can be saved.
std::optional<SaveRefusal> save_refusal(const PlayerHeld& held);

} // namespace openbl::game
