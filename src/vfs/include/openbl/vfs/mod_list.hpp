#pragma once

// The mod menu's list (docs/MODS.md#menu): every mod installed, which are
// ticked, and the order they are asked for in; and the set played last,
// which a plain start plays again.

#include "openbl/vfs/mods.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace openbl::vfs {

class ModList {
public:
    struct Entry {
        ModInfo mod;
        bool on = false;
    };

    // `playing`: the mods mounted now, ticked, in their order (one played
    // from a folder of its own is listed with the installed ones). The rest
    // follow by name. The legacy mods come first, so that they load first and
    // what OpenBL's mods change in their files holds.
    ModList() = default;
    ModList(std::filesystem::path game_dir, std::filesystem::path user_mods, const std::vector<ModInfo>& playing);

    const std::vector<Entry>& entries() const { return entries_; }
    // Ticks or unticks it. A mod whose manifest cannot be used is not ticked.
    void toggle(std::size_t index);
    // One just installed: in the place of the one of its id, if there is one,
    // else the last of its kind, not ticked. Where it is.
    std::size_t put(const ModInfo& mod);
    // One place up (-1) or down (1) among those of its kind; where it is now.
    std::size_t move(std::size_t index, int by);
    bool can_move(std::size_t index, int by) const;

    // The ticked mods, lowest priority first, as resolve_mods takes them.
    std::vector<std::string> wanted() const;
    // What they come to: the order they load in, or why they cannot be played.
    const ModOrder& order() const { return order_; }
    const std::string& problem() const { return problem_; }

private:
    void resolve();

    std::filesystem::path game_dir_, user_mods_;
    std::vector<Entry> entries_;
    std::string reordered_; // Said until the ticks or the order change.
    ModOrder order_;
    std::string problem_;
};

// The set the menu started last, kept in the user folder (lastset.txt): its
// folder's name in modsets/. Taking it removes it, and it is written again
// once the menu shows: mods that end the program as it starts are not
// played again by the next plain start.
std::optional<std::string> take_last_set(const std::filesystem::path& user_dir);
// Empty: no mods.
void write_last_set(const std::filesystem::path& user_dir, const std::string& set);

// The game's folder the user chose (docs/MODS.md#game-folder), kept in the
// user folder's gamedir.txt; nothing if none was, or the game is no longer
// there.
std::optional<std::filesystem::path> read_game_dir(const std::filesystem::path& user_dir);
void write_game_dir(const std::filesystem::path& user_dir, const std::filesystem::path& game_dir);
// The install root for a folder picked by hand: the root itself or its
// Vampire folder. Nothing if the game is in neither.
std::optional<std::filesystem::path> install_root(const std::filesystem::path& picked);

} // namespace openbl::vfs
