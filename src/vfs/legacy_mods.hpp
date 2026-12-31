#pragma once

// The mods made for the original that OpenBL knows by name
// (docs/MODS.md#legacy): they say nothing of themselves that a program can
// read, and would be listed by their folders ("tfn").

#include "openbl/vfs/mods.hpp"

namespace openbl::vfs {

// Gives a known mod its name, author, a line about it and, if its readme is
// there, `readme_version`. Any other stays as it is. Its id is left alone.
void name_legacy_mod(ModInfo& mod);

} // namespace openbl::vfs
