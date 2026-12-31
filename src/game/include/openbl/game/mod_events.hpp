#pragma once

// The scripts of mods made for OpenBL (docs/MODS.md#events; OpenBL's): each
// mod's openbl/main.py is told what happens in the game, by functions of
// known names, and has a dictionary the save keeps. What happened is told
// once the game's step is over, never in the middle of it.

#include "openbl/formats/keyvalues.hpp"
#include "openbl/game/mod_interface.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/mod_settings.hpp"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

inline constexpr std::string_view kModScript = "openbl/main.py";

struct ModEvent {
    std::string_view name;       // "on_npc_died".
    std::string_view parameters; // "npc, killer, kind".
    int count = 0;               // Of parameters. A function may take fewer: the first ones.
    bool answers = false;        // Asked before it happens, and decides (docs/MODS.md#deciding).
};
// Every event there is, as docs/MODS.md#events lists them.
std::span<const ModEvent> mod_events();
const ModEvent* mod_event(std::string_view name);

// How a blow came, by its damage bits: "fire", "bullet", "blade", ... "other".
std::string_view damage_word(int bits);

class ModEvents {
public:
    // Of the mods mounted, those made for OpenBL that have a script. Without
    // any, nothing here does anything.
    ModEvents(const vfs::GameFileSystem& files, script::PythonHost& scripts, script::OutputSink output);

    bool any() const { return !mods_.empty(); }
    // What the mods' scripts show (docs/MODS.md#interface), for the program to
    // draw; a mod without a script has one too if it says so.
    ModInterface& elements() { return interface_; }

    // A new game's first map is up, or a loaded one's (`save`: its root, null
    // for a save of the original's): the scripts are run anew, with what the
    // save has of theirs, and told.
    void start_game(sim::World& world, const std::string& map, const vfs::ModSettings& settings, bool with_character);
    void load_game(sim::World& world, const std::string& map, const vfs::ModSettings& settings, const formats::KvNode* save);
    // The save's block "mod_data", if there is anything to keep: what mods not
    // played now had is kept as it was.
    void save(formats::KvNode& root) const;

    // For World::set_rulings. The player may use `target` unless a mod's
    // may_use gives back 0, or a text, which says why; and a blow's points as
    // the mods' change_damage leave them, in load order.
    bool may_use(sim::World& world, sim::EntityId target);
    float change_damage(sim::EntityId victim, sim::EntityId attacker, float points, int bits);
    // A game is about to begin or be loaded: nobody is asked until its scripts
    // are read.
    void rest();

    // To be told with the next step.
    void character_made();
    void talk(sim::EntityId npc, bool begins);
    void set_settings(const vfs::ModSettings& settings);

    // The step is over: everything that happened in it, then the calls whose
    // time has come. `now` is the time played.
    void deliver(sim::World& world, double now);
    // What the player did in a mod's window, to that mod: at once, as the game
    // may be paused while one is up.
    void deliver_windows(double now);
    // Before the player leaves a map, and once they are in the next.
    void map_left(sim::World& world, double now);
    void map_entered(sim::World& world, const std::string& map, bool first);

private:
    using Value = script::PythonHost::ModValue;
    using Values = std::vector<Value>;
    struct Mod {
        std::size_t index = 0; // In the file system's mods().
        std::string id, version;
        bool runs = false;     // Its script was read without a mistake.
        std::map<std::string, script::PythonHost::ModFunction> functions; // The events it hears of.
        std::map<std::string, int> raised, too_long; // By function: raised running; stopped, ever.
        std::set<std::string> off;                   // Not called again until the next load.
        std::vector<std::pair<std::string, std::string>> settings;
    };
    struct Timer {
        double at = 0; // Time played.
        script::PythonHost::ModTimer call;
    };
    struct Told {
        std::string_view event;
        Values values;
        int mod = -1; // For that one alone; -1 for all.
    };
    // What the player had when last looked at.
    struct Seen {
        bool known = false, dead = false, frenzy = false, fighting = false;
        int humanity = 0, masquerade = 0, experience = 0;
        std::map<std::string, int, sim::ILess> items, quests;
        sim::EntityId victim = sim::kNoEntity; // Bitten, and
        int drunk = 0;                         // what was had of them.
    };

    void load_scripts(const vfs::ModSettings& settings);
    void take_settings(Mod& mod, const vfs::ModSettings& settings);
    bool wants(std::string_view event) const;
    void tell(std::string_view event, const Values& values, int only = -1);
    void call(Mod& mod, const std::string& function, const std::function<script::PythonHost::ModCall()>& run);
    std::optional<Value> ask(Mod& mod, const std::string& function, const Values& values); // Nothing: no answer.
    void take_timers(); // And what they show.
    static Seen look(const sim::World& world);
    void watch(sim::World& world, const std::vector<sim::World::Happening>& happened);
    void print(const std::string& text) const;

    const vfs::GameFileSystem& files_;
    script::PythonHost& scripts_;
    script::OutputSink output_;
    std::vector<Mod> mods_; // In load order.
    ModInterface interface_;
    std::vector<Timer> timers_;
    std::vector<Told> queue_;
    std::vector<formats::KvNode> kept_; // Blocks of mods that have no script running now.
    Seen seen_;
    double now_ = 0;
};

} // namespace openbl::game
