#pragma once

// The developer console (docs/UI.md#console): what engine.dll's command
// buffer does with the lines typed into gameui.dll's console dialog, and
// what that dialog keeps (its output, its history, its completions). The
// dialog itself is ui::ConsoleDialog.
//
// A line is split into commands at line breaks and at ';' outside double
// quotes (Cbuf_Execute); each is tokenized (whitespace apart, a quoted
// string one token, "//" ending it). Cmd_ExecuteString (0x2002e9f0) then
// tries the aliases, the commands and the cvars by the first token, without
// case; a line typed into the console that none of them takes runs as
// Python in __main__, whole, as an interactive line (0x200dab20:
// PyRun_ConsoleString with Py_single_input, so `1+2` prints 3, and a
// traceback when it raises). No "Unknown command" is printed.

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <streambuf>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

class Console {
public:
    using Args = std::vector<std::string>; // args[0] is the command's name, as typed.
    using Handler = std::function<void(const Args& args)>;

    // Where a line comes from. Typed: the console's own entry (and what it
    // runs: aliases, exec'd files). Script: the game's (`ccmd`, a key's
    // binding, a mod's cfg at the start); one no command takes is reported,
    // not run as Python, unless it is a call ("toggleSpeed()", as the mods'
    // aliases have them). OpenBL's: the original runs it as Python too, but
    // its commands are the engine's whole set, while OpenBL's names many it
    // has not built. An alias and an exec'd file run as what ran them.
    enum class Source { Typed, Script };
    // The dialog's two colours (CGameConsoleDialog::Print and DPrint,
    // 0x100120a0 and 0x100120c0): its foreground, and the scheme's
    // BrightControlText for developer messages.
    enum class Tone { Normal, Developer };
    struct Line {
        std::string text;
        Tone tone = Tone::Normal;
    };
    // An entry of the completion list: what the list shows (a cvar with its
    // value in quotes: `cl_bob "0.01"`) and what choosing it puts in the
    // entry (the name; a history entry's whole line).
    struct Completion {
        std::string shown, text;
    };

    // Registers echo, clear, help, find, cmdlist, cvarlist, alias, exec,
    // incrementvar and the cvar developer.
    Console();
    ~Console();
    Console(const Console&) = delete;
    Console& operator=(const Console&) = delete;

    void add_command(std::string name, std::string help, Handler run);
    // A cvar this console keeps; `changed` hears each new value.
    void add_cvar(std::string name, std::string value, std::string help,
                  std::function<void(const std::string&)> changed = {});
    // A cvar kept elsewhere (the options' cvars), read and written through these.
    void add_cvar(std::string name, std::string help, std::function<std::string()> get,
                  std::function<void(const std::string&)> set);
    // A command or cvar by that name (without case).
    bool has(std::string_view name) const;
    bool is_cvar(std::string_view name) const;
    // Whether a line starting with `name` does something: an alias, a
    // command, a cvar, or a call.
    bool takes(std::string_view name) const;
    // Whether `name` is an alias, which stands before a command of its name.
    bool aliased(std::string_view name) const;
    // Every cvar and its value.
    void each_cvar(const std::function<void(const std::string& name, const std::string& value)>& see) const;
    // Hears every cvar set, after it is.
    void on_cvar(std::function<void(const std::string& name, const std::string& value)> hear) { heard_ = std::move(hear); }
    std::optional<std::string> cvar(std::string_view name) const;
    bool set_cvar(std::string_view name, std::string_view value);

    // What a typed line no alias, command or cvar takes does: the program
    // runs it as Python. Without one it is reported as unknown.
    void set_fallback(std::function<void(std::string_view text)> fallback);
    // exec's files: cfg/<name> read through this (nullopt: missing).
    void set_reader(std::function<std::optional<std::string>(std::string_view path)> reader);

    // Runs a line (several commands, as above).
    void execute(std::string_view text, Source source = Source::Typed);
    // The dialog's Submit (0x10012c40): "] text" printed, the line run,
    // then kept in the history.
    void submit(std::string_view text);

    // Output. Safe from any thread; text without a line break waits for the
    // rest of its line.
    void print(std::string_view text, Tone tone = Tone::Normal);
    // A developer message: printed only while the cvar developer is set (Con_DPrintf).
    void dprint(std::string_view text);
    // -condebug (engine.dll 0x2003ef10, Con_Printf's 0x2003f308): what is
    // printed is also added to the end of `file` (the original's
    // logs/console.log), from now on; the lines it holds already go first.
    // False if the file cannot be written.
    bool log_to(const std::filesystem::path& file);
    void clear();
    // The lines so far (the last one possibly not yet ended), oldest first.
    std::vector<Line> lines() const;
    // The last line has no line break yet (else what comes next starts a
    // line of its own, which the dialog shows empty meanwhile, as the
    // original's RichText does after a line's "\n").
    bool last_line_open() const;
    // Goes up with every change to lines().
    std::uint64_t revision() const;

    // The entry's history (CGameConsoleDialog::AddToHistory, 0x10013180):
    // at most 100 lines, oldest first; a line typed again moves to the end.
    void remember(std::string_view text);
    const std::vector<std::string>& history() const { return history_; }
    // RebuildCompletionList (0x100120e0): for an empty entry the history;
    // else every command and cvar whose name starts with `partial`
    // (without case), by name.
    std::vector<Completion> completions(std::string_view partial) const;

    // The commands of a line, each as written (Cbuf_Execute's split).
    static std::vector<std::string> split(std::string_view text);
    // A command's tokens (Cmd_TokenizeString).
    static Args tokenize(std::string_view command);

    // Copies everything written to `stream` (std::cout) into the console as
    // well, until the returned object is destroyed.
    class Capture;
    std::unique_ptr<Capture> capture(std::ostream& stream);

private:
    struct Entry {
        std::string name, help;
        Handler run; // Commands.
        bool is_cvar = false;
        std::string value; // Kept here (no get).
        std::function<std::string()> get;
        std::function<void(const std::string&)> set;
    };
    Entry* find(std::string_view name);
    const Entry* find(std::string_view name) const;
    void run_command(std::string_view command, Source source, int depth);
    void print_cvar(const Entry& e);
    void add_builtins();

    std::map<std::string, Entry, std::less<>> entries_;        // By lower-case name.
    std::map<std::string, std::string, std::less<>> aliases_; // By lower-case name.
    std::function<void(std::string_view)> fallback_;
    std::function<std::optional<std::string>(std::string_view)> reader_;
    std::function<void(const std::string&, const std::string&)> heard_;
    Source source_ = Source::Typed; // The command running came from here.
    int depth_ = 0;                 // Aliases and exec'd files it is in.
    std::vector<std::string> history_;

    mutable std::mutex output_mutex_;
    std::ofstream log_; // -condebug's file.
    std::vector<Line> lines_;
    bool line_open_ = false; // The last line has no line break yet.
    std::uint64_t revision_ = 0;
};

class Console::Capture final : public std::streambuf {
public:
    Capture(Console& console, std::ostream& stream);
    ~Capture() override;
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

protected:
    int_type overflow(int_type ch) override;
    std::streamsize xsputn(const char* s, std::streamsize n) override;
    int sync() override;

private:
    Console& console_;
    std::ostream& stream_;
    std::streambuf* original_;
    std::mutex mutex_;
};

} // namespace openbl::game
