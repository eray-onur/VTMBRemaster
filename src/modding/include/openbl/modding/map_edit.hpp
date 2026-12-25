#pragma once

// A map's entities as a mod is changing them (docs/MOD_EDITOR.md#maps): the
// list below the mod, each entity at its place, and what the mod makes of it,
// saved as a patch (docs/MODS.md#maps) in which every entity keeps the place
// or the name it had when the mod was last saved, so that saves made with the
// mod still know them.

#include "openbl/formats/entity_patch.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::modding {

class MapEdit {
public:
    // `below`: the map's entity text without the mod (with what the mods it
    // needs change); `patch`: the mod's own patch of it, empty for none;
    // `mod`: its id. With `whole` the mod has the map as its own file: `below`
    // is that file's text, nothing is compared, and text() is what is saved.
    // `static_props`: the list is the map's static props, not its entities
    // (formats::PatchedEntities). Throws formats::FormatError if the text
    // cannot be read.
    MapEdit(std::string_view below, std::string_view patch, std::string mod, bool whole = false, bool static_props = false);

    enum class State {
        Same,    // As below the mod.
        Changed, // The mod changes it.
        Removed, // The mod removes it.
        New,     // The mod adds it.
        None,    // Nothing there: an empty place in the list, or a new one taken back.
    };
    struct Entity {
        formats::BspEntityPairs pairs; // Without the name of a new one.
        std::string name;              // A new one's, as the patch calls it.
    };
    // Each entity keeps its number while this is alive.
    std::size_t size() const { return now_.size(); }
    const Entity& at(std::size_t i) const { return now_[i]; }
    State state(std::size_t i) const;
    // As it is below the mod; null for a new one.
    const formats::BspEntityPairs* below(std::size_t i) const { return i < below_.size() ? &below_[i] : nullptr; }
    // The last value of a key; empty if it has none.
    std::string_view value(std::size_t i, std::string_view key) const;

    // Each is a step to take back, unless `same_step` and the step before
    // changed only this entity (a value dragged).
    void set(std::size_t i, formats::BspEntityPairs pairs, bool same_step = false);
    void set_value(std::size_t i, std::string_view key, std::string_view value, bool same_step = false);
    void remove(std::size_t i);
    void restore(std::size_t i); // As below the mod.
    // A new one; its name is made from its class, or `name` if that is free.
    std::size_t add(formats::BspEntityPairs pairs, std::string_view name = {});
    // Another name for a new one; false if it cannot be called so or another is.
    bool rename(std::size_t i, std::string_view name);

    // How many steps have been taken and not taken back: it grows by one with
    // each change that is a step of its own.
    std::size_t step() const { return at_; }
    bool can_undo() const { return at_ > 0; }
    bool can_redo() const { return at_ < steps_.size(); }
    // The entity the step changed, to show it; none if there is nothing to take back.
    std::optional<std::size_t> undo();
    std::optional<std::size_t> redo();
    bool changed() const { return at_ != saved_; }
    void saved() { saved_ = at_; }

    bool whole() const { return whole_; }
    // The mod's patch: empty if it changes nothing.
    std::string patch() const;
    // All the entities, as a map holds them.
    std::string text() const;
    // The list with its places kept: an empty block where one is removed, a
    // new one under its name ("openbl_id" "<mod>/<name>"). As a map's static
    // props are written into it (formats/static_props.hpp).
    std::string places_text() const;
    // What of the patch given fitted nothing: lost when it is saved.
    const std::vector<std::string>& problems() const { return problems_; }
    std::size_t changes() const; // Entities changed, removed or new.

private:
    struct Change {
        std::size_t index = 0;
        Entity before, after;
    };
    void step(std::size_t i, Entity after, bool same_step);
    std::string free_name(std::string_view wanted, bool numbered) const;

    std::string mod_;
    bool whole_ = false;
    std::size_t own_ = 0; // How many are the map's own: those behind them were added by mods below.
    std::vector<formats::BspEntityPairs> below_;
    std::vector<Entity> now_;
    std::vector<std::vector<Change>> steps_;
    std::size_t at_ = 0, saved_ = 0;
    std::vector<std::string> problems_;
};

} // namespace openbl::modding
