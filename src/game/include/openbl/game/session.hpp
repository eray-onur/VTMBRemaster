#pragma once

// A game being played: the character rules, the Python script host, and every
// map visited so far, each with its world as the player left it (the
// original keeps each visited map's state the same way, in its saves). Level
// changes move the player, with their character, from one map to the next.

#include "openbl/formats/bsp.hpp"
#include "openbl/game/dialogue.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// A map's name as doors and the console write it, in any of the forms the
// shipped maps use ("hw_hub_1", "hw_hub_1.bsp", "maps/la_hub_1.bsp"):
// "hw_hub_1", lowercase.
std::string map_name(std::string_view name);

struct SessionOptions {
    // The player's character at the start: a new character of this clan.
    std::string clan = "Brujah";
    bool female = false;
    script::OutputSink output; // Script output; standard output if empty.
    // Called for each map's world when it is first created, before it
    // starts (to trace its I/O, for example).
    std::function<void(sim::World&)> on_new_world;
};

class Session {
public:
    // Loads the rules and starts the script host. Throws std::invalid_argument
    // for an unknown clan.
    explicit Session(const vfs::GameFileSystem& files, SessionOptions options = {});
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Starts a new game on `map` ("sm_hub_1"), as the console's map command:
    // the player a new character. Throws std::runtime_error if there is no
    // such map.
    void start(std::string_view map);
    // Runs the current map's clock, then carries out a level change it asked
    // for. True if the map changed.
    bool advance(double seconds);
    // Carries out a pending level change now; true if the map changed. A
    // change to a map that does not exist is reported and dropped.
    bool change_level();

    const std::string& map() const { return current_->name; }
    const formats::BspFile& bsp() const { return *current_->bsp; }
    sim::World& world() { return *current_->world; }
    script::PythonHost& scripts() { return *scripts_; }
    const sim::Rules& rules() const { return rules_; }

    // Starts talking with an NPC that has a dialogue file ("dialogname").
    // False if it has none, the file is missing, or no starting condition
    // holds.
    bool start_dialogue(sim::EntityId npc);
    // The conversation going on, or null; it is dropped once it ends.
    Dialogue* dialogue();
    std::size_t maps_visited() const { return maps_.size(); }
    std::size_t level_changes() const { return level_changes_; }

private:
    struct Map {
        std::string name;
        std::unique_ptr<formats::BspFile> bsp;
        std::unique_ptr<sim::World> world;
    };
    Map* find(std::string_view name);
    Map& load(std::string_view name);
    void enter(Map& map); // Binds the scripts and imports the level script.

    const vfs::GameFileSystem& files_;
    SessionOptions options_;
    sim::Rules rules_;
    std::vector<std::unique_ptr<Map>> maps_; // In the order first visited.
    // After the maps: it goes first, while the worlds it is bound to exist.
    std::unique_ptr<script::PythonHost> scripts_;
    Map* current_ = nullptr;
    std::unique_ptr<Dialogue> dialogue_;
    std::size_t level_changes_ = 0;
};

} // namespace openbl::game
