#pragma once

// A mod as it is being made: the files of the game and of the mods it needs
// under it, read only, and its own over them, saved as patches where that can
// be done (docs/MOD_EDITOR.md).

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/mod_package.hpp"
#include "openbl/vfs/mods.hpp"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::modding {

struct NewMod {
    std::string id, name, author, description;
    std::vector<std::string> needs; // Mods' ids.
};
// Makes the mod's folder in `mods_dir`, named by its id, with its manifest.
// Throws formats::FormatError: an id that cannot be one or is taken.
std::filesystem::path create_mod(const std::filesystem::path& mods_dir, const NewMod& mod);

class ModProject {
public:
    // `mod`: its id, folder's name or path. Throws formats::FormatError.
    ModProject(const std::filesystem::path& game_dir, const std::filesystem::path& user_mods, const std::string& mod);

    const vfs::ModInfo& info() const { return mod_; }
    // The game and what the mod needs, without the mod.
    const vfs::GameFileSystem& base() const { return *base_; }
    // False for a legacy mod, wherever it is, and for any in the game's own
    // folder: OpenBL never writes to those. A new mod that needs it can change
    // it.
    bool editable() const { return editable_; }

    // The first four are changed in the editor, the rest shown.
    enum class Kind { Table, Dialogue, Script, Map, Model, Material, Texture, Particle, Sound };
    static bool edited(Kind kind) { return kind <= Kind::Map; }
    // Nullopt: not a file the editor knows.
    static std::optional<Kind> kind_of(std::string_view path);

    enum class State {
        Game,    // Not the mod's: the game's, or that of one it needs.
        Patched, // The mod changes it by a patch.
        Whole,   // The mod's own in place of one below it.
        New,     // The mod's own, with none below it.
    };
    struct File {
        std::string path;
        Kind kind = Kind::Table;
        State state = State::Game;
    };
    // The files of these kinds there are, by path.
    std::vector<File> files() const;
    State state(const std::string& path) const;

    // A file's bytes without the mod and with it; nullopt if there is none.
    std::optional<std::string> base_text(const std::string& path) const;
    std::optional<std::string> text(const std::string& path) const;
    // Any file's bytes with the mod, as it stands now: a recording.
    std::optional<std::vector<std::byte>> read(const std::string& path) const;
    bool exists(const std::string& path) const;
    // The file a table's value names, as the game looks for it: a model, a
    // sound, a particle effect, a picture. Empty if it names none there is.
    std::string named_file(std::string_view value) const;
    // The game with the mod, as it stood when it was opened or last read again.
    const vfs::GameFileSystem& with() const { return *with_; }
    // Finds the files put in the mod's folder or taken from it since. Those
    // got from with() are gone then.
    void read_again();
    // The mod's patch of it, as it stands in the file; empty if there is none.
    std::string patch(const std::string& path) const;

    struct Saved {
        State state = State::Game;
        std::string note; // Why a patch would not do, if so.
    };
    // Writes a table so that it says what `entries` do: as a patch; as a
    // whole file if the mod has it whole already, if there is none below it
    // or if no patch can make it. Nothing is left of the mod's if it says
    // what the one below does. Throws std::runtime_error if it cannot write.
    Saved save_table(const std::string& path, const std::vector<formats::KvNode>& entries);
    // The same for a dialogue's lines.
    Saved save_dialogue(const std::string& path, const std::vector<formats::DlgLine>& lines);
    // Writes a script: the patch of one below it, or the mod's own.
    Saved save_script(const std::string& path, const std::string& text);
    // A map as it is below the mod, or the mod's own if it has it whole
    // (`whole`); nullopt if there is none.
    struct MapBelow {
        std::vector<std::byte> bytes;
        bool whole = false;
    };
    std::optional<MapBelow> map_below(const std::string& path) const;
    // Writes what the mod does to a map's entities: `patch` (MapEdit::patch)
    // as patches/maps/<map>.ent, or nothing left of the mod's if it is
    // empty; `text` (MapEdit::text) into the mod's own map if it has it whole.
    // And to its static props (formats/static_props.hpp) likewise:
    // `props_patch` as patches/maps/<map>.props, `props_text` (the whole
    // list) built into the mod's own map. Throws std::runtime_error.
    Saved save_map(const std::string& path, const std::string& patch, const std::string& text,
                   const std::string& props_patch = {}, const std::optional<std::string>& props_text = std::nullopt);
    // The mod's patch of a map's static props; empty for none.
    std::string props_patch(const std::string& path) const;
    // Writes a file that is no table, dialogue or script, as cfg/autoexec.cfg.
    void save_text(const std::string& path, const std::string& text);
    // Sees that the manifest asks for at least this mod format.
    void need_format(const std::string& format);
    // What the manifest says of the mod to its players. Throws
    // std::runtime_error: a version that is none (dotted numbers).
    struct Details {
        std::string name, version, author, description;
    };
    Details details() const { return {mod_.name, mod_.version, mod_.author, mod_.description}; }
    void set_details(const Details& details);
    // Takes back all the mod does to a file.
    void revert(const std::string& path);

private:
    std::filesystem::path own(const std::string& path) const;
    std::filesystem::path own_patch(const std::string& path) const;
    std::filesystem::path own_props_patch(const std::string& path) const;
    void write(const std::filesystem::path& file, const std::string& text) const;
    void set_manifest(const std::vector<std::pair<std::string, std::string>>& values) const;

    std::filesystem::path game_dir_;
    std::vector<std::string> folders_; // The mods', this one last.
    vfs::ModInfo mod_;
    std::unique_ptr<vfs::GameFileSystem> base_, with_;
    bool editable_ = false;
};

// Packs a mod to share (docs/MODS.md#sharing-a-mod). Its files that are the
// same as those below them, copies of the game's, are left out: they do
// nothing, and are not the mod's to give away.
struct Shared {
    vfs::PackedMod packed;
    std::vector<std::string> copies; // Left out as such.
};
// `out`: the .zip, or a folder it gets its name in: the mod's id and version.
// Throws formats::FormatError.
Shared pack_to_share(const std::filesystem::path& game_dir, const std::filesystem::path& user_mods, const std::string& mod,
                     const std::filesystem::path& out);
std::string package_name(const vfs::ModInfo& mod);

} // namespace openbl::modding
