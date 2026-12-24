#pragma once

// Turns the tables and dialogues a mod brings whole into patches of the
// game's (docs/MODS.md#patches-from-whole-files).

#include <cstddef>
#include <string>
#include <vector>

namespace openbl::vfs {
class GameFileSystem;
}

namespace openbl::modding {

struct FilePatch {
    std::string path;    // "vdata/system/stats.txt".
    std::string patch;   // Empty if the file says what the one below it does.
    std::string problem; // Why no patch can make it; then the whole file must stay.
    std::size_t whole = 0; // The whole file's bytes.
};

// Whether files at this path can be patched by entries: tables and dialogue.
bool patchable(const std::string& path);

// The files of `with`'s mods past those of `without` that take the place of
// one of `without`'s, each with the patch that does the same, by path.
std::vector<FilePatch> patches_for_whole_files(const vfs::GameFileSystem& without, const vfs::GameFileSystem& with);

} // namespace openbl::modding
