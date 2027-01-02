#pragma once

// What the program needs of the desktop around it: where the game is
// installed, and telling the user something without a window or a console.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace openbl::platform {

class Window;

struct InstallCandidate {
    std::string from; // "Steam", "GOG"; empty: the program's own folder or the one over it.
    std::filesystem::path dir;
};
// Folders the game may be installed in, the program's own first. Not checked
// for the game's files.
std::vector<InstallCandidate> game_install_candidates();

// Started from the desktop, there is no terminal to write to (a console
// opened only for this program is closed): what the program writes goes to
// `log` instead. Started from a terminal, or with its output going
// elsewhere, nothing changes. True if the log is used.
bool log_without_terminal(const std::filesystem::path& log);

// A message box; returns once it is closed.
void show_error(const std::string& title, const std::string& text);

// A question with these buttons, the first the default and the last what
// closing the box or Escape answers; the one clicked, or nothing if the box
// could not be shown.
std::optional<std::size_t> ask(const std::string& title, const std::string& text, const std::vector<std::string>& buttons);

// The system's folder picker, opened at `start` and over `window` if there
// is one; returns once it is done with. Nothing: cancelled.
std::optional<std::filesystem::path> pick_folder(const std::string& title, const std::filesystem::path& start,
                                                 const Window* window = nullptr);

// The same for a file whose name ends in one of `endings` ("zip;7z"), which
// the picker calls `kind`.
std::optional<std::filesystem::path> pick_file(const std::string& title, const std::string& kind, const std::string& endings,
                                               const Window* window = nullptr);

// Has the graphics driver keep the shaders it compiles in `dir`, a folder of
// the program's own, where it can be told (NVIDIA's); before the window and
// the device are made. The folder all programs share holds 1 GiB, and full
// it kept nothing new: every start compiled for 20 s to 3 minutes
// (docs/ARCHITECTURE.md decision 9). Past `most` bytes it is emptied first:
// shaders of older versions are never thrown out. Nothing is done where the
// user has chosen a folder (the variable is set already), or for a path not
// in plain ASCII, which the driver may not find. True if it was told.
bool keep_shaders_in(const std::filesystem::path& dir, std::uintmax_t most = 256u << 20);

// Starts a program and leaves it running by itself. False if it could not be.
bool start_program(const std::filesystem::path& program, const std::vector<std::string>& arguments);
// The folder this program is in.
std::filesystem::path program_dir();
// Shows a folder in the system's file manager.
void show_folder(const std::filesystem::path& dir);

} // namespace openbl::platform
