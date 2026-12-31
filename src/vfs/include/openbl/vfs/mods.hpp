#pragma once

// Mods: the folders that mount over the game, what they say of themselves
// (openbl_mod.txt), and the order they load in (docs/MODS.md).

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::vfs {

inline constexpr std::string_view kModManifest = "openbl_mod.txt";

// The mod format this OpenBL reads (docs/MODS.md#the-format): the second
// number goes up as mods can do more, the first when a mod of before would
// be read otherwise.
inline constexpr std::string_view kModFormat = "1.10";

// Legacy: made for the original, by a manifest that says so (`made_for`) or by
// having none. OpenBL: made for this program (docs/MODS.md#kinds).
enum class ModKind { Legacy, OpenBL };

struct ModInfo {
    struct Need {
        std::string id;
        std::string version; // The least that will do; empty for any.
    };

    // Lower case. A mod without a manifest (the Unofficial Patch, any mod
    // made for the original) goes by its folder's name.
    std::string id;
    std::string name;
    std::string version; // Dotted numbers; empty if it does not say.
    // A known legacy mod's, from its readme: to be shown, and nothing else. No
    // save and no other mod's `needs` goes by it.
    std::string readme_version;
    // The mod format it is made for; 1.0 if it does not say. A later one than
    // kModFormat is a `problem`.
    std::string format = "1.0";
    std::string author;
    std::string description;
    std::vector<Need> needs;            // Load before it, and are added with it.
    std::vector<std::string> after;     // Load before it if they are played too.
    std::vector<std::string> conflicts; // Cannot be played with it.
    std::filesystem::path dir;
    ModKind kind = ModKind::Legacy;
    bool manifest = false;
    bool installed = false; // In one of find_mods' folders, so its id finds it again.
    // Its own dlls, 32-bit code for the original's program, which OpenBL
    // cannot run.
    std::vector<std::filesystem::path> native_code;
    std::string problem; // Why its manifest cannot be used; empty if it can.

    bool legacy() const { return kind == ModKind::Legacy; }
    const std::string& shown_version() const { return version.empty() ? readme_version : version; }
};

// The mod in a folder. Never throws on a bad manifest: `problem` says.
ModInfo read_mod(const std::filesystem::path& dir);
// The same from its manifest's text, into one named by its folder.
void read_mod_manifest(ModInfo& mod, std::string_view text);
// One of the game's folders (python, vdata, ...), either case: what makes the
// folder it is in a mod.
bool is_content_folder(std::string_view name);

// The mods beside the game's "Vampire" folder (where the original's -game
// finds them) and in `user_mods` (OpenBL's own, <user folder>/mods), by id.
// A folder is one if it has a manifest or game content (python/, vdata/,
// packs...).
std::vector<ModInfo> find_mods(const std::filesystem::path& game_dir, const std::filesystem::path& user_mods = {});

struct ModOrder {
    std::vector<ModInfo> mods;      // Lowest priority first: the last one wins.
    std::vector<std::string> notes; // What the player should know, one a line.
};

// The mods to mount for those asked for, each by its id, its folder's name or
// a path: what they need is added, and each comes after what it needs and
// after what it asks to follow, otherwise in the order asked. Throws
// formats::FormatError if one is missing, too old, in conflict with another,
// unusable, or if they need each other in a circle.
ModOrder resolve_mods(const std::filesystem::path& game_dir, const std::filesystem::path& user_mods,
                      const std::vector<std::string>& wanted);

// Dotted versions, number by number ("1.10" after "1.9", "1" the same as
// "1.0"): negative when `a` is the older.
int compare_versions(std::string_view a, std::string_view b);

// Mod sets: mods played together, with saves and settings of their own, each
// a folder of <user folder>/modsets.
//
// The folder's name for mods played without naming a set: "+a+b", which no
// named set can have.
std::string unnamed_set(const std::vector<ModInfo>& mods);
// Letters, digits, spaces, '-', '_' and '.', not starting or ending with a
// space or a dot.
bool valid_set_name(std::string_view name);
// The set's list of mods, its folder's set.txt, as resolve_mods takes them.
// Reading throws formats::FormatError if there is none.
std::vector<std::string> read_mod_set(const std::filesystem::path& set_dir);
// The folder a set's mods play, in lower case: the last legacy mod's, else the last's (GameFileSystem::played_folder, without mounting
// anything). `set_mods` as read_mod_set gives them; one not among `known` is
// taken for a folder of that name. Empty for no mods.
std::string played_folder_of(const std::vector<std::string>& set_mods, const std::vector<ModInfo>& known);
bool write_mod_set(const std::filesystem::path& set_dir, const std::vector<ModInfo>& mods);

} // namespace openbl::vfs
