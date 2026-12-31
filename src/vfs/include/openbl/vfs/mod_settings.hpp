#pragma once

// What the player can set of the mods played (docs/MODS.md#settings): each
// mod for OpenBL may say in its openbl/settings.txt what there is to set, and
// Options lists it on the Mods page. The values are the mod set's.

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::vfs {

class GameFileSystem;

struct ModSetting {
    enum class Kind { Switch, Number, Choice, Key };
    struct Option {
        std::string value, name;
    };
    Kind kind = Kind::Switch;
    std::string key;  // As scripts and rules name it, in lower case.
    std::string name; // As the page shows it.
    std::string help; // A line under the list while it is pointed at.
    std::string standard;            // (A Key's value: its name in scripts/kb_keys.lst, "j", "F5", "MOUSE3".) Its value until the player changes it.
    double min = 0, max = 1, step = 1; // A Number's.
    std::vector<Option> options;       // A Choice's.

    // The value nearest to `text` that it can have.
    std::string valid(std::string_view text) const;
    // As the page shows it: "On", "3", a Choice's name.
    std::string shown(std::string_view value) const;
    // The value `steps` on from this one: a Switch and a Choice go round, a
    // Number stops at its ends, a Key is as it is.
    std::string next(std::string_view value, int steps) const;
};

// What is wrong in one of a mod's openbl/*.txt.
struct ModFileProblem {
    std::size_t mod = 0; // Its index in GameFileSystem::mods().
    std::string path;
    std::size_t line = 0;
    std::string message;
};

class ModSettings {
public:
    struct Group {
        std::string mod, name; // Its id and its name.
        std::vector<ModSetting> settings;
    };

    ModSettings() = default;
    // Those of the mods mounted, in load order, each at its standard.
    explicit ModSettings(const GameFileSystem& files, std::vector<ModFileProblem>* problems = nullptr);

    const std::vector<Group>& groups() const { return groups_; }
    const ModSetting* find(std::string_view mod, std::string_view key) const;
    // Nothing if the mod has no such setting.
    std::optional<std::string> value(std::string_view mod, std::string_view key) const;
    // A word is 0.
    std::optional<double> number(std::string_view mod, std::string_view key) const;
    void set(std::string_view mod, std::string_view key, std::string_view value);
    void set_standard();

    // The set's mod_settings.txt. Values of mods not played now stay in it.
    void read(const std::filesystem::path& file);
    bool write(const std::filesystem::path& file) const;

private:
    std::vector<Group> groups_;
    std::map<std::string, std::map<std::string, std::string>> values_; // By mod and key; only those that were set.
};

} // namespace openbl::vfs
