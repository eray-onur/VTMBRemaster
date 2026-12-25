#pragma once

// A running game taking what the mod editor changed in its mods
// (docs/MODS.md#changes-while-playing): what files changed since they were
// mounted, and the two files the programs talk through.

#include "openbl/vfs/mods.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openbl::vfs {

// Every file of some mods' folders, by its whole path: its size and time.
using FolderFiles = std::map<std::filesystem::path, std::pair<std::uintmax_t, std::filesystem::file_time_type>>;
FolderFiles folder_files(const std::vector<ModInfo>& mods);
// The files made, changed or removed between the two, as the game's paths; a
// patch counts as the file it changes. Sorted, each once.
std::vector<std::string> changed_files(const std::vector<ModInfo>& mods, const FolderFiles& before, const FolderFiles& now);

// The editor's word to the game that there are changes, and the game's
// answers. Both are small files, each written whole.
class ChangeLine {
public:
    explicit ChangeLine(std::filesystem::path file) : file_(std::move(file)) {}

    // The editor's: asks the game, and what it last answered to that.
    void ask();
    struct Answer {
        bool done = false; // Else it waits for something.
        std::string text;
    };
    std::optional<Answer> answer() const;

    // The game's: the last question there is (empty: none), by its number.
    std::string asked() const;
    void reply(const std::string& number, bool done, const std::string& text) const;

private:
    std::filesystem::path file_;
    std::string number_; // Of the last asked here.
};

} // namespace openbl::vfs
