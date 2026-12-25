#pragma once

// Turns the tables and dialogues a mod brings whole into patches of the
// game's, and its maps whose entities alone differ
// (docs/MODS.md#patches-from-whole-files).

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
// Where in a mod the patch of a file goes: patches/<path>, a map's entities
// in patches/maps/<map>.ent.
std::string patch_path(const std::string& path);
// And the patch of a map's static props: patches/maps/<map>.props.
std::string props_patch_path(const std::string& map);

// The files of `with`'s mods past those of `without` that take the place of
// one of `without`'s, each with the patch that does the same, by path.
std::vector<FilePatch> patches_for_whole_files(const vfs::GameFileSystem& without, const vfs::GameFileSystem& with);

} // namespace openbl::modding
