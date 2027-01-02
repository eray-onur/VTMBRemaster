#pragma once

#include "openbl/formats/mdl.hpp"
#include "openbl/formats/vpk.hpp"
#include "openbl/vfs/mods.hpp"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <array>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace openbl::vfs {

// Read-only view of a game content directory (the "Vampire" folder), with
// optional mod folders layered on top (e.g. "Unofficial_Patch", a sibling of
// "Vampire" in the install root).
//
// Resolution order, highest priority first:
//   1. Mod folders, the last one given first; within each, loose files, then
//      its archives in the order of 3.
//   2. Loose files under the content directory (how patches ship).
//   3. packNNN.vpk data archives as the original mounts them: 000 and up to
//      the first number missing, the highest first, then 100 and up likewise
//      (docs/formats/vpk.md#override-order).
// With mods, only the last one's save/ and cfg/config.cfg are seen: they
// belong to the folder played.
// Directory-index archives (see VpkKind::DirectoryIndex) contribute directory listings only.
class GameFileSystem {
public:
    // Accepts either the install root or its "Vampire" content directory.
    // Throws formats::FormatError if an archive is malformed.
    // `mods` name folders in the install root (or are absolute paths).
    // Throws formats::FormatError if a mod folder is missing.
    explicit GameFileSystem(const std::filesystem::path& game_dir, const std::vector<std::string>& mods = {});

    struct Source {
        enum class Kind { Loose, Archive } kind;
        std::filesystem::path file; // Loose file or archive path.
    };

    const std::filesystem::path& content_dir() const { return content_dir_; }
    // The mods mounted, lowest priority first.
    const std::vector<ModInfo>& mods() const { return mods_; }
    // The folder played, whose name the scripts know and whose settings and
    // saves count: the last legacy mod's (ModKind), which an add-on made for
    // OpenBL and played over it does not take the place of; the last mod's if
    // there is none; the game's without mods.
    const std::filesystem::path& played_dir() const { return mods_.empty() ? content_dir_ : mods_[played_mod()].dir; }
    // Its name (sys.moddir, which the mod loader sets for the scripts).
    std::string played_folder() const { return played_dir().filename().string(); }
    const std::vector<std::unique_ptr<formats::VpkArchive>>& archives() const { return archives_; }
    // Archives in the folders that the original would not open either, past a
    // gap in the numbers.
    const std::vector<std::filesystem::path>& skipped_packs() const { return skipped_packs_; }
    // With mods: the mods' own dlls and the mod loader's plugins (Bin/loader's
    // .vtm and .asi). They patch the original's 32-bit program, so OpenBL
    // cannot run them, and what they change is missing.
    const std::vector<std::filesystem::path>& native_code() const { return native_code_; }

    bool exists(std::string_view path) const;
    std::optional<Source> source_of(std::string_view path) const;
    std::optional<std::vector<std::byte>> read(std::string_view path) const;
    // The file as the game without mods has it.
    std::optional<std::vector<std::byte>> read_game(std::string_view path) const;

    // What a mod made for OpenBL has in its own openbl/ folder, which is no
    // part of the game's files: each mod's is its own (docs/MODS.md#settings,
    // #group-rules). `mod` is its index in mods(). Nothing for a legacy mod's.
    std::optional<std::vector<std::byte>> read_own(std::size_t mod, std::string_view path) const;

    // The model at `path` parsed (formats::parse_mdl) once, and shared by
    // everyone who asks for it: the renderers, NPC actions, the player's
    // moves... (null if it is missing or malformed). Thread-safe.
    std::shared_ptr<const formats::MdlFile> model(std::string_view path) const;
    // Lets go of the parsed models no one else holds now: those the last
    // map used and this one does not (called once a map is up).
    void trim_models() const;

    // All resolvable file paths (normalized), sorted.
    std::vector<std::string> list_files() const;
    bool is_directory(std::string_view path) const;

    // Number of (path, lower-priority source) pairs hidden by a higher-priority source.
    std::size_t shadowed_count() const { return shadowed_count_; }

    // A file more than one mod brings, differently: one mod's is used, and
    // what the others changed in it is lost.
    struct Conflict {
        std::string path;
        std::size_t winner = 0;          // Index into mods().
        std::vector<std::size_t> losers; // Those whose file differs, lowest priority first.
    };
    // By path. Reads every file in question.
    std::vector<Conflict> conflicts() const;

    // Patches (docs/MODS.md#patches): a mod's patches/vdata/... changes
    // entries of the table vdata/..., patches/dlg/... lines of a dialogue,
    // and patches/python/... is run after a script, in its module. read()
    // gives the file with the mods' changes in it, made in load order. A
    // mod's patch is lost if a later mod brings the whole file.
    struct PatchNote {
        std::string path; // The file's.
        std::size_t mod = 0;
        std::string message;
        std::string patch; // The patch's place in the mod, where it is not patches/<path>'s own (a map's static props).
    };
    // What patches could not do.
    const std::vector<PatchNote>& patch_problems() const { return patch_problems_; }
    struct PatchConflict {
        std::string path;
        std::size_t winner = 0, loser = 0; // Mods.
        std::string entry; // The entry both change; empty where the whole file is the winner's.
    };
    const std::vector<PatchConflict>& patch_conflicts() const { return patch_conflicts_; }
    // The files patched, sorted.
    std::vector<std::string> patched_files() const;

    // A mod's patches/maps/<map>.ent changes the entities of maps/<map>.bsp
    // (docs/MODS.md#maps, formats::PatchedEntities), and its
    // patches/maps/<map>.props the map's static props
    // (docs/MODS.md#static-props, formats/static_props.hpp). read() gives the
    // map with the mods' changes in it; they are made then, not at the start, as
    // maps are large. read_map does the same and says what could not be done.
    struct MapPatchNotes {
        std::vector<PatchNote> problems;
        std::vector<PatchConflict> conflicts;
    };
    std::optional<std::vector<std::byte>> read_map(std::string_view path, MapPatchNotes& notes) const;
    // The maps patched ("maps/<map>.bsp"), sorted, those there are not too.
    std::vector<std::string> patched_maps() const;
    // A model's box in its own space (lo, hi: its .mdl's hull), by which a
    // static prop a mod places is given its leaves and the map's changed
    // places are known (formats::ModelBox); none if it cannot be read.
    std::optional<std::array<std::array<float, 3>, 2>> model_box(std::string_view model) const;

    // A file the scripts wrote in the folder played (vfs::ScriptFiles): kept
    // at `file`, it is seen over everything mounted, patches too; an empty
    // `file` ends that. Thread-safe, as reading is. A model already parsed
    // stays as it was.
    void set_written(std::string_view path, const std::filesystem::path& file);
    // What a file holds from now on, over what was mounted: one changed while
    // the game runs (docs/MODS.md#changes-while-playing). Read and found so;
    // not listed if it was not there. Thread-safe.
    void set_fresh(std::string_view path, std::vector<std::byte> bytes);
    // The same for a file made from the others, which are as they were (a
    // map's node graph for the nodes its mods give it: game::Session).
    void set_derived(std::string_view path, std::vector<std::byte> bytes) const;
    // The files that set_written and set_fresh have changed since `turn`,
    // which is moved on to now: for who keeps what they read. 0 is the
    // start. Thread-safe, and cheap when there are none.
    std::vector<std::string> changed_since(std::uint64_t& turn) const;

    // Resolves the content directory for an install root or content dir, or nullopt.
    static std::optional<std::filesystem::path> find_content_dir(const std::filesystem::path& game_dir);

private:
    static constexpr std::size_t kGame = static_cast<std::size_t>(-1);
    struct Resolved {
        std::size_t archive = 0; // Index into archives_, or npos for a loose file.
        std::size_t entry = 0;
        std::filesystem::path loose_file;
        std::size_t mod = kGame; // Index into mods_, or kGame.
    };
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    const Resolved* resolve(std::string_view path) const;
    struct Folder;
    void mount(Folder folder, std::size_t mod, bool hide_user_files);
    std::optional<std::vector<std::byte>> read(const Resolved& file) const;
    std::size_t played_mod() const; // Its index; there is a mod.
    void apply_patches();
    template <class Text>
    void apply_patches(const std::string& path, const Resolved& file, const std::vector<Resolved>& patches, Text& text);
    std::optional<std::filesystem::path> written(std::string_view path) const;

    std::filesystem::path content_dir_;
    std::vector<ModInfo> mods_;
    std::vector<std::filesystem::path> skipped_packs_;
    std::vector<std::filesystem::path> native_code_;
    std::vector<std::unique_ptr<formats::VpkArchive>> archives_;
    std::unordered_map<std::string, Resolved> files_;
    std::unordered_map<std::string, Resolved> game_files_; // The game's own that a mod's hides.
    // The files of lower mods that a higher one's hides, by path.
    std::unordered_map<std::string, std::vector<Resolved>> contested_;
    std::map<std::string, std::vector<Resolved>> patches_; // By file; lowest mod first.
    std::unordered_map<std::string, std::vector<std::byte>> patched_;
    std::map<std::string, std::vector<Resolved>> map_patches_; // By map; lowest mod first.
    std::map<std::string, std::vector<Resolved>> map_prop_patches_; // Their static props', likewise.
    std::map<std::pair<std::size_t, std::string>, Resolved> own_; // openbl/..., by mod.
    std::vector<PatchNote> patch_problems_;
    std::vector<PatchConflict> patch_conflicts_;
    std::unordered_set<std::string> directories_;
    std::size_t shadowed_count_ = 0;
    std::map<std::string, std::filesystem::path, std::less<>> written_;
    mutable std::shared_mutex written_mutex_;
    std::atomic<bool> any_written_ = false;
    mutable std::map<std::string, std::vector<std::byte>, std::less<>> fresh_; // Under written_mutex_ too.
    mutable std::atomic<bool> any_fresh_ = false;
    std::atomic<std::uint64_t> turn_ = 0;         // One on with each change.
    std::map<std::string, std::uint64_t> turns_; // Each changed file's last; under written_mutex_.
    mutable std::mutex models_mutex_;
    mutable std::unordered_map<std::string, std::shared_ptr<const formats::MdlFile>> models_;
};

} // namespace openbl::vfs
