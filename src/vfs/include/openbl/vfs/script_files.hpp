#pragma once

// The files the game's scripts may use (docs/scripting/README.md#files).
//
// In the original, scripts open files as any program does, from the install
// folder they run in. Here they see an install of their own: paths under a
// made-up working folder ("C:\Game"), whose folders are the game's and the
// mods'. They read what is really there, but what they write goes to a folder
// of the set played, and is what they read afterwards. Nothing outside those
// folders can be named, and the install is never written.

#include "openbl/vfs/mods.hpp"

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::vfs {

class GameFileSystem;

class ScriptFiles {
public:
    static constexpr std::string_view kRoot = "C:\\Game"; // nt.getcwd()'s.
    static constexpr std::uint64_t kMaxFile = 64ull << 20;  // Read or written whole.
    static constexpr std::uint64_t kMaxTotal = 256ull << 20; // All that is written.

    struct Options {
        std::filesystem::path install_root; // What the paths' first folder is looked for in.
        std::vector<ModInfo> mods;          // Those mounted: a user folder's mod is found by its folder's name too.
        std::filesystem::path written;      // Where what scripts write is kept; empty: they cannot write.
        // The other sets' `written`: a mod's export for its sequel, played as
        // another set, is found there (read only).
        std::vector<std::filesystem::path> others;
        // The settings in force, which stand for <played>/cfg/config.cfg.
        std::string played; // The folder played.
        std::filesystem::path config;
        // The other sets' settings, each with the folder its set plays (lower
        // case): they stand for that folder's cfg/config.cfg, where the
        // original keeps a mod's settings (read only). Prelude II copies the
        // player's key bindings from Prelude I's.
        std::vector<std::pair<std::string, std::filesystem::path>> other_configs;
    };
    // `game`, if any, sees what is written in the folder played
    // (GameFileSystem::set_written), what was written before included; it
    // must outlive this.
    explicit ScriptFiles(Options options, GameFileSystem* game = nullptr);

    // `path` as FOLDER/REST, its parts in lower case ("" is the working
    // folder); nullopt if it leads anywhere else or cannot be a file's name.
    static std::optional<std::string> resolve(std::string_view path);
    // A file's name for the game to read by: a full path into one of the
    // folders ("C:\\Game\\CQU\\vdata\\signs\\ach.txt", from nt.getcwd()) as the
    // game's own ("vdata/signs/ach.txt"); any other as it is.
    static std::string game_name(std::string_view path);

    enum class Error { None, NotFound, Denied, Exists, NotEmpty, IsFolder, NotFolder, TooLarge, Failed };
    struct Info {
        bool folder = false;
        std::uint64_t size = 0;
        std::time_t modified = 0;
        bool writable = false;
    };
    std::optional<Info> stat(std::string_view path) const;
    std::optional<std::vector<std::string>> list(std::string_view folder) const; // Names, sorted; nullopt: no such folder.
    Error read(std::string_view path, std::string& data) const;
    // The whole file; its folder must be there.
    Error write(std::string_view path, std::string_view data);
    // Whether write() could write it, by its name and folder.
    Error can_write(std::string_view path) const;
    Error make_folder(std::string_view path);
    // Only what scripts wrote goes; what is in the install is denied.
    Error remove(std::string_view path);
    Error remove_folder(std::string_view path);
    Error rename(std::string_view from, std::string_view to);

private:
    // Where a resolved path is read: written, else real; nullopt if nowhere.
    std::optional<std::filesystem::path> find(const std::string& path) const;
    std::vector<std::filesystem::path> places(const std::string& path) const; // Every place it could be, first wins.
    bool is_config(const std::string& path) const;
    void tell_game(const std::string& path) const;
    std::uint64_t written_size() const;
    // written_size() as last counted and kept up with each write since:
    // counting it anew for each file made the Unofficial Patch's new game, which
    // writes some thirty, stand the longer. None: to be counted.
    std::optional<std::uint64_t> written_total_;

    Options options_;
    GameFileSystem* game_ = nullptr;
    std::map<std::string, std::filesystem::path> folders_; // The first part, in lower case, and what it is.
};

} // namespace openbl::vfs
