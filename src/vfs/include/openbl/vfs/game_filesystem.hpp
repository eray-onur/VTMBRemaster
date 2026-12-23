#pragma once

#include "openbl/formats/mdl.hpp"
#include "openbl/formats/vpk.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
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
    // Mounted mod folders, lowest priority first.
    const std::vector<std::filesystem::path>& mod_dirs() const { return mod_dirs_; }
    // The folder played, by name: the last mod's, or "Vampire" (sys.moddir,
    // which the mod loader sets for the scripts).
    std::string played_folder() const {
        return (mod_dirs_.empty() ? content_dir_ : mod_dirs_.back()).filename().string();
    }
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

    // A folder beside "Vampire" that holds game content (python/, vdata/,
    // maps/, packs...): what -game takes.
    struct ModFolder {
        std::string name;
        std::filesystem::path dir;
        std::vector<std::filesystem::path> native_code; // Its own dlls, which OpenBL cannot run.
    };
    // The install's mod folders, by name.
    static std::vector<ModFolder> find_mods(const std::filesystem::path& game_dir);

    // Resolves the content directory for an install root or content dir, or nullopt.
    static std::optional<std::filesystem::path> find_content_dir(const std::filesystem::path& game_dir);

private:
    struct Resolved {
        std::size_t archive = 0; // Index into archives_, or npos for a loose file.
        std::size_t entry = 0;
        std::filesystem::path loose_file;
    };
    static constexpr std::size_t npos = static_cast<std::size_t>(-1);

    const Resolved* resolve(std::string_view path) const;
    void mount(const std::filesystem::path& root, bool hide_user_files);

    std::filesystem::path content_dir_;
    std::vector<std::filesystem::path> mod_dirs_;
    std::vector<std::filesystem::path> skipped_packs_;
    std::vector<std::filesystem::path> native_code_;
    std::vector<std::unique_ptr<formats::VpkArchive>> archives_;
    std::unordered_map<std::string, Resolved> files_;
    std::unordered_set<std::string> directories_;
    std::size_t shadowed_count_ = 0;
    mutable std::mutex models_mutex_;
    mutable std::unordered_map<std::string, std::shared_ptr<const formats::MdlFile>> models_;
};

} // namespace openbl::vfs
