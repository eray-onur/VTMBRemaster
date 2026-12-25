#pragma once

// A map's static props (the models built into it: docs/formats/maps.md) as a
// list a mod can change (docs/MODS.md#static-props): each prop written as an
// entity is, so that formats::PatchedEntities patches the list as it does a
// map's entities, and the map file written again with the list in it.
//
//   "classname"      "prop_static"
//   "model"          "models/scenery/..."
//   "origin"         "x y z"
//   "angles"         "pitch yaw roll"
//   "skin"           "0"
//   "solid"          "6"   0: nothing meets it, 2: its box, 6: its collision model
//   "disableshadows" "0"   1: it shades no light (flag 0x10)
//   "fademindist"    "0"   it fades from here
//   "fademaxdist"    "0"   to here, where it is gone; 0 or less: it does not fade
//   "lightingorigin" "x y z"   where it is lit from, if not from its middle
//
// A prop a mod removed leaves an empty place and new ones go to the end, as
// with entities, so that the others keep their places for the next mod's
// patch; a new one has "openbl_id" "<mod>/<name>". The map file keeps both
// (the places gone and the names) in a part of its game lump that is
// OpenBL's ('OBsp'), and in another ('OBch') where what is solid in the map
// is no longer as it was built: the boxes of solid props moved, removed or
// added, for which the node graph's links are walked again
// (docs/formats/ai_graphs.md#rebuilding).

#include "openbl/formats/bsp.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::formats {

inline constexpr std::uint32_t kStaticPropPart = 0x73707270;   // 'sprp', version 4.
inline constexpr std::uint32_t kStaticPlacesPart = 0x4f427370; // 'OBsp': OpenBL's.
inline constexpr std::uint32_t kMapChangesPart = 0x4f426368;   // 'OBch': OpenBL's.
inline constexpr std::string_view kStaticPropClass = "prop_static";

// The game lump's 'sprp' part.
struct BspStaticPropLump {
    std::vector<std::string> models;   // As the file names them (128 bytes each at most, with the end).
    std::vector<std::uint16_t> leaves; // The leaves each prop is seen from, one prop's after another's.
    std::vector<BspStaticProp> props;
};
// Throws FormatError.
BspStaticPropLump parse_static_prop_lump(std::span<const std::byte> part);
std::vector<std::byte> write_static_prop_lump(const BspStaticPropLump& lump);

// A prop as an entity's keys, and a number as they have it: the shortest
// that reads back as the same.
BspEntityPairs static_prop_pairs(const BspStaticProp& prop, std::string_view model);
std::string number_text(float value);

// A map's static props as a list of entities: text, as its entities are.
// Throws FormatError if it is no map.
std::string bsp_static_prop_text(std::span<const std::byte> bsp);

// What cannot be made a static prop in such a list, one line each:
// "static prop 12: no model". Those are left as they were (a new one: out).
std::vector<std::string> static_prop_problems(std::string_view text);

// A model's box in its own space (lo, hi); none if there is no such model.
using ModelBox = std::function<std::optional<std::array<Vec3, 2>>(std::string_view model)>;

struct StaticPropsWritten {
    std::vector<std::byte> bsp;
    std::size_t changed = 0, added = 0, removed = 0; // Against the file given.
};
// The map with the props of `text` (a list as bsp_static_prop_text gives
// it, changed) in place of its own. Props left as they are stay byte for
// byte; with nothing changed the file is the one given. A changed or new
// prop gets the leaves its model's box touches (`box`; a 32-unit cube
// without it), which is OpenBL's: the original's compiler takes them from
// the model's collision. Throws FormatError if `bsp` is no map or `text`
// no list.
StaticPropsWritten with_bsp_static_props(std::span<const std::byte> bsp, std::string_view text, const ModelBox& box = {});

} // namespace openbl::formats
