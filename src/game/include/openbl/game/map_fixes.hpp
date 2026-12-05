#pragma once

// Corrections OpenBL makes to the shipped maps' entities as a map loads,
// for the original's slips that change play (docs/ORIGINAL_ISSUES.md). Each
// is narrow: it finds an entity by its class, name and keys, and changes one
// key or one output, so a map that differs (a mod's) is left alone.

#include "openbl/formats/bsp.hpp"

#include <string_view>
#include <vector>

namespace openbl::game {

// Applies the corrections for `map` (its name without folder or extension,
// "sp_observatory_2") to its entities (both of the BSP's lists); the
// number made.
int apply_map_fixes(std::string_view map, formats::BspFile& bsp);

} // namespace openbl::game
