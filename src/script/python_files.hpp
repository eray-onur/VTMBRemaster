#pragma once

// Files as scripts use them (docs/scripting/README.md#files): the nt module,
// the built-ins open and execfile, and imp.load_source, over
// vfs::ScriptFiles. No Python code reaches the disk any other way.

#include "openbl/vfs/script_files.hpp"

#include <string>
#include <string_view>

namespace openbl::script {

// Puts them in place, once the interpreter runs. `files` must outlive it;
// null: every one raises (IOError, OSError or ImportError).
void install_files(vfs::ScriptFiles* files);

// Python 2.1 compiles source with \n line ends only, ending in a newline.
std::string unix_lines(std::string_view text);

} // namespace openbl::script
