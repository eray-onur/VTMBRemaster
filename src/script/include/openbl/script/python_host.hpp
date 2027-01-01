#pragma once

// The Python script host (docs/ARCHITECTURE.md, decision 3): the game's own
// scripts run unmodified in the Python 2.1 that OpenBL embeds, with the module
// API the original engine gives them (docs/scripting/README.md).
//
// Like the original, the host keeps one interpreter for the whole session:
// modules imported on one map (and their globals) are still there on the
// next. Modules come from the game's file system (loose files, packs and
// mods), never from the disk directly.

#include "openbl/sim/script_host.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"
#include "openbl/vfs/script_files.hpp"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace openbl::script {

// Reads a game file by its path ("python/vamputil.py"), or nullopt.
using FileReader = std::function<std::optional<std::string>(std::string_view path)>;
// Reads through a game file system, which must outlive the reader.
FileReader read_from(const vfs::GameFileSystem& files);
// Where print statements, warnings and tracebacks go.
using OutputSink = std::function<void(std::string_view text)>;

struct ScriptStats {
    std::size_t statements = 0; // Run through run(), exec() and eval().
    std::size_t errors = 0;     // Statements, expressions and level scripts that raised.
    std::size_t imports = 0;    // Modules loaded from the game's files.
    // Inputs scripts called on entities that no class understood, by "class.Input".
    std::map<std::string, std::size_t> unhandled_inputs;
};

class PythonHost final : public sim::ScriptHost {
public:
    // Starts the interpreter as the original does: python/ and python/lib/
    // on the module search path, the engine's `vampire` module built in, the
    // global variables object `G`, then `from vampire import *` and
    // `from vamputil import *` in __main__. Python 2.1 keeps its state in
    // process globals, so one host may exist at a time (a second throws
    // std::logic_error). `output` defaults to standard output. `mod_dir` is
    // sys.moddir, the name of the folder played, which the community's mod
    // loader sets and mods' scripts import (`from sys import moddir`).
    // `files` are those the scripts may open (docs/scripting/README.md#files);
    // null: none.
    explicit PythonHost(FileReader read, OutputSink output = {}, const std::string& mod_dir = "Vampire",
                        std::unique_ptr<vfs::ScriptFiles> files = {});
    ~PythonHost() override;
    PythonHost(const PythonHost&) = delete;
    PythonHost& operator=(const PythonHost&) = delete;

    // The world whose entities scripts see; null for none. Entity objects
    // scripts kept from an earlier world report it as deleted. Unbind (or
    // bind another) before the world is destroyed.
    void bind(sim::World* world);
    // A map's level script (worldspawn's "levelscript"): adds python/<name>/
    // to the search path and runs `from <name> import *` in __main__. False if
    // it raised (the traceback goes to the output).
    bool load_level(std::string_view name);

    // sim::ScriptHost: an entity output's statement, run in __main__.
    void run(std::string_view statement, const sim::ScriptContext& context) override;
    // sim::ScriptHost: an expression's truth in __main__ (test()).
    std::optional<bool> check(std::string_view expression, const sim::ScriptContext&) override {
        return test(expression);
    }
    // Runs Python source in __main__; false if it raised.
    bool exec(std::string_view source);
    // Runs one statement as an interactive line (Py_single_input), as the
    // original runs a piece of a dialogue cell; false if it raised.
    bool exec_single(std::string_view source);
    // A line typed into the console (engine.dll 0x200dab20): run as
    // exec_single runs it, its traceback alone printed when it raises (no
    // "Python error in" before it). False if it raised.
    bool exec_console(std::string_view source);
    // Reads a script without running it: what is wrong with its syntax, or
    // nullopt.
    enum class Syntax { File, Statement, Expression };
    struct SyntaxMistake {
        std::size_t line = 0; // 0 if not known.
        std::string message;  // "invalid syntax".
    };
    std::optional<SyntaxMistake> syntax(std::string_view source, Syntax kind);
    // Evaluates an expression in __main__: its str(), or nullopt if it raised.
    std::optional<std::string> eval(std::string_view expression);
    // Evaluates an expression for its truth (Python's), or nullopt if it raised.
    std::optional<bool> test(std::string_view expression);
    // Whether G's variable of that name is set as the travel maps mean it (a
    // whole number other than 0; vampire.dll 0x10199520).
    bool flag_set(std::string_view name);
    // G's variables as Python literals, by name, for OpenBL's saves: those
    // whose repr() evaluates back to an equal value (numbers, strings, and
    // lists, tuples and dictionaries of them); "morgue" is the morgue's.
    std::vector<std::pair<std::string, std::string>> saved_globals();
    // Empties G, then sets each variable (and the morgue) from its literal.
    void restore_globals(const std::vector<std::pair<std::string, std::string>>& literals);

    // Sets a name in __main__ to an entity's object (None for kNoEntity):
    // dialogue's `npc` and `pc`.
    void set_entity(std::string_view name, sim::EntityId id);

    // The console as scripts reach it (docs/scripting/README.md): `ccmd.NAME
    // = "ARGS"` queues the console line "NAME ARGS", which the game takes
    // here; `cvar.NAME` reads a console variable (an int, a float or a
    // string) that the game set here or a script set; setting one also queues
    // the line that sets the console's. Unknown ones raise. Names are without
    // case.
    std::vector<std::string> take_console_commands();
    void set_cvar(std::string_view name, std::string value);
    std::optional<std::string> cvar(std::string_view name) const;
    // Where ModSetting(mod, name) finds what the player has set of a mod
    // (docs/MODS.md#settings): nothing if the mod has no such setting.
    void set_mod_settings(std::function<std::optional<std::string>(std::string_view, std::string_view)> find);

    // The scripts of mods for OpenBL (docs/MODS.md#events; game::ModEvents):
    // each mod's openbl/main.py is a module of its own, out of the game's
    // scripts' sight, with what `vampire`, vamputil and the module `openbl`
    // have, its `data` (a dictionary the save keeps) and its `settings`.
    // `path` is what tracebacks call it. Loaded again it starts anew. False if
    // it raised or did not end.
    using ModSettingValues = std::vector<std::pair<std::string, std::string>>; // By key: numbers, or a choice's text.
    bool load_mod(const std::string& id, std::string_view source, std::string_view path, const ModSettingValues& settings = {});
    // The functions its script defines at its top level, and what they take (at
    // least, at most).
    struct ModFunction {
        std::string name;
        int least = 0, most = 0;
    };
    std::vector<ModFunction> mod_functions(const std::string& id) const;
    struct ModEntity {
        sim::EntityId id = sim::kNoEntity;
    };
    using ModValue = std::variant<std::monostate, long, double, std::string, ModEntity>;
    enum class ModCall { Fine, Raised, TooLong };
    // Calls one of a mod's functions. It is broken off after `seconds`
    // (TooLong), not counting what the game's own scripts take that run from
    // it; one call of the engine's or of Python's own C code is not broken off.
    ModCall call_mod(const std::string& id, const std::string& function, const std::vector<ModValue>& args,
                     double seconds = 0.5);
    // The same for one that answers: what it gave back, nothing for None or
    // what is neither a number nor a text (told). While it runs it can look
    // at everything and change nothing but its own `data`: what would change
    // the game raises.
    struct ModAnswer {
        ModCall call = ModCall::Fine;
        ModValue value;
    };
    ModAnswer ask_mod(const std::string& id, const std::string& function, const std::vector<ModValue>& args, double seconds = 0.5);
    // Calls asked for by `after(seconds, function, ...)` since last taken; the
    // arguments a literal tuple. call_mod_timer calls one.
    struct ModTimer {
        std::string mod;
        double seconds = 0;
        std::string function, args;
    };
    std::vector<ModTimer> take_mod_timers();
    ModCall call_mod_timer(const ModTimer& timer, double seconds = 0.5);
    // What `show(element, key=value, ...)` and `hide(element)` asked for since
    // last taken (docs/MODS.md#interface; game::ModInterface): the elements
    // are those of the mod's openbl/interface.txt, whose names it is given
    // before its script is loaded.
    struct ShownValue {
        std::string text; // A number as it is written; "" for None.
        bool list = false;
        std::vector<std::map<std::string, std::string>> rows; // A list's: a dictionary each, or its "item".
    };
    using ShownValues = std::map<std::string, ShownValue>; // Keys in lower case.
    struct ModShow {
        std::string mod, element;
        bool on = true;
        ShownValues values;
    };
    void set_mod_elements(const std::string& id, std::vector<std::string> names);
    std::vector<ModShow> take_mod_shows();
    // `data` for a save: a literal "(key, value)" for each entry that can be
    // written as one, the others told; and back: what the mod's script made
    // it as it was loaded, then these over it.
    std::vector<std::string> mod_data(const std::string& id);
    void set_mod_data(const std::string& id, const std::vector<std::string>& entries);
    void set_mod_values(const std::string& id, const ModSettingValues& values); // `settings`.

    // For the module `openbl`: map_name() and mod_played().
    void set_map_name(std::string name);
    const std::string& map_name() const;
    void set_mods_played(std::vector<std::string> ids);

    const ScriptStats& stats() const;

    // The game's frames, as OneOfSet counts them: the game calls this once
    // a frame (Session::advance).
    void next_frame();

    struct Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace openbl::script
