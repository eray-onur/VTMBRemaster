#pragma once

// A mod's changes to the things in a map (docs/MODS.md#maps): the map's
// entity text with single entities changed, removed and added, in place of a
// copy of the whole map. A patch is written as the entity text is, one block
// a thing, and its keys say what to do:
//
//   "#" "412"           the map's 412th entity (the world is 0); and
//   "?key" "value"      what it has there, by which it is known if the map's
//                       list is another's (a mod's own copy of the map)
//   "key" "value"       set the value (of the first such key; added if none)
//   "+key" "value"      another pair of that key, at the end: an output
//   "-key" "value"      remove the pairs of that key with this value; with
//                       an empty value, all of that key
//   "-" ""              remove the entity
//   "+" "name"          a new entity, of the plain keys that follow; the name
//                       is its own in this mod and map, and never changes
//
// A removed entity leaves an empty block and new ones go to the end, so the
// others keep their places, by which saves know them. A new one carries
// "openbl_id" "<mod>/<name>", and "#" "<mod>/<name>" is how a later patch
// names it. Entities not changed stay byte for byte.

#include "openbl/formats/bsp.hpp"

#include <cstddef>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::formats {

inline constexpr std::string_view kEntityIdKey = "openbl_id";

class PatchedEntities {
public:
    // Throws FormatError if the text is no entity list. With `static_props`
    // the list is a map's static props (formats/static_props.hpp): its first
    // is one like the others, where an entity list's is the map itself, and
    // the problems call them static props.
    explicit PatchedEntities(std::string text, bool static_props = false);

    // Applies a patch of `owner`'s (any number, for `Override`), whose new
    // entities are named after `mod`. What cannot be done is left out and
    // reported; a patch that does not parse is left out whole.
    void apply(std::string_view patch, std::size_t owner, std::string_view mod);

    std::string text() const;

    struct Problem {
        std::size_t owner = 0;
        std::size_t line = 0; // Of the patch.
        std::string message;
    };
    const std::vector<Problem>& problems() const { return problems_; }

    // A key one owner's patch set and a later one's set otherwise, or an
    // entity one changed and a later one removed.
    struct Override {
        std::size_t owner = 0, loser = 0;
        std::string entry; // "#412 prop_dynamic door1: skin".
    };
    const std::vector<Override>& overrides() const { return overrides_; }

private:
    struct Thing {
        BspEntityPairs pairs, original;
        std::size_t begin = 0, end = 0; // In the text; none for a new one.
        bool changed = false, removed = false, added = false;
        std::map<std::string, std::size_t> set_by; // Lower-case key, or "" for the whole.
    };

    std::string text_;
    bool static_props_ = false;
    std::vector<Thing> things_;
    std::vector<Problem> problems_;
    std::vector<Override> overrides_;
};

// The patch that makes the entities of `to` out of those of `from` (both
// entity text): what a mod that brings a whole map with only its entities
// changed could bring instead. Entities are told apart by what they hold, not
// by their places. Checked by applying it.
struct EntityDiff {
    std::string patch;   // Empty if nothing differs.
    std::string problem; // Not empty: no patch makes `to`, and why.
    std::size_t changed = 0, added = 0, removed = 0;
};
EntityDiff diff_entities(std::string_view from, std::string_view to);

// A patch's blocks, for one who knows which entity became which (the mod
// editor; diff_entities finds that out by likeness).
// The block that makes `now` of `was`, the entity at `place`: its number in
// the map's list, or "<mod>/<name>" for one a mod added. `now` null or
// empty: it is removed. Empty if nothing differs.
std::string entity_patch_block(std::string_view place, const BspEntityPairs& was, const BspEntityPairs* now);
// The block of a new entity called `name`.
std::string new_entity_block(std::string_view name, const BspEntityPairs& pairs);
// Whether a new entity can be called so: letters, digits, '_' and '-'.
bool entity_name_fits(std::string_view name);
// A list of entities as a map has it; empty ones are left out.
std::string entity_list_text(const std::vector<BspEntityPairs>& entities);

// A map file's entity text, and the file with another in its place. Throw
// FormatError if it is no map.
std::string_view bsp_entity_text(std::span<const std::byte> bsp);
std::vector<std::byte> with_bsp_entity_text(std::vector<std::byte> bsp, std::string_view text);

} // namespace openbl::formats
