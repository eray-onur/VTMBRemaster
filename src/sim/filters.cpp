// Filters: filter_activator_name, _class, _inventory, _feat, _mass and
// filter_multi (docs/scripting/triggers.md#filters).

#include "openbl/sim/filters.hpp"

#include "classes.hpp"
#include "openbl/sim/player.hpp"

#include <cstdlib>
#include <string>

namespace openbl::sim {

namespace {

// Case-insensitive, a trailing '*' matching any ending (as names resolve).
bool matches(std::string_view pattern, std::string_view name) {
    if (!pattern.empty() && pattern.back() == '*') {
        pattern.remove_suffix(1);
        return name.size() >= pattern.size() && iequals(name.substr(0, pattern.size()), pattern);
    }
    return iequals(pattern, name);
}

// The activator's character sheet: the player's own, or an NPC's.
const Character* sheet_of(World& world, EntityId id) {
    Player* player = world.player();
    return player && id == player->id() ? player->character() : world.character(id);
}

// filter_activator_name: the activator's name ("filtername"; 34 in 21 maps,
// mostly NPCs walking into triggers: "Ash", "prostitut*").
class FilterName final : public Filter {
public:
    using Filter::Filter;

protected:
    bool test(World& world, EntityId activator) override {
        const Entity* e = world.entity(activator);
        return e && matches(value("filtername"), e->targetname());
    }
};

// filter_activator_class: the activator's class ("filterclass": "player",
// "npc_vzombie").
class FilterClass final : public Filter {
public:
    using Filter::Filter;

protected:
    bool test(World& world, EntityId activator) override {
        const Entity* e = world.entity(activator);
        return e && matches(value("filterclass"), e->classname());
    }
};

// filter_activator_inventory (Bloodlines'): the activator carries the item
// ("item_name": the theatre's wireless cameras, the temple's idols).
class FilterInventory final : public Filter {
public:
    using Filter::Filter;

protected:
    bool test(World& world, EntityId activator) override {
        const Character* c = sheet_of(world, activator);
        if (!c) {
            return false;
        }
        const auto it = c->items.find(std::string(value("item_name")));
        return it != c->items.end() && it->second > 0;
    }
};

// filter_activator_feat (Bloodlines'): the activator's feat at least
// "feat_level" ("feat_name": la_malkavian_2's bookshelf, Inspection 5).
class FilterFeat final : public Filter {
public:
    using Filter::Filter;

protected:
    bool test(World& world, EntityId activator) override {
        const Character* c = sheet_of(world, activator);
        const auto level = c ? c->trait(value("feat_name")) : std::nullopt;
        return level && *level >= static_cast<int>(number("feat_level"));
    }
};

// filter_activator_mass (CFilterMass, vampire.dll 0x10107f80; ch_temple_2's
// mass_filter, "filtermass" 25): the mass of the activator's physics object
// above "filtermass"; one with none does not pass. A character's is its
// shadow's: 85 kg, Source's player's, not read in Bloodlines.
class FilterMass final : public Filter {
public:
    using Filter::Filter;

protected:
    bool test(World& world, EntityId activator) override {
        constexpr float kCharacterMass = 85.0f;
        const float least = number("filtermass");
        if (const PhysicsProps::Body* b = world.physics().body(activator)) {
            return b->mass > least;
        }
        const Player* player = world.player();
        return ((player && player->id() == activator) || world.character(activator)) && kCharacterMass > least;
    }
};

// filter_multi: Filter01..Filter05, all of them passing (filtertype 0) or
// any (1).
class FilterMulti final : public Filter {
public:
    using Filter::Filter;

protected:
    bool test(World& world, EntityId activator) override {
        const bool any = number("filtertype") == 1;
        bool seen = false;
        for (int i = 1; i <= 5; ++i) {
            char key[16];
            std::snprintf(key, sizeof(key), "Filter%02d", i);
            const std::string_view name = value(key);
            if (name.empty()) {
                continue;
            }
            seen = true;
            const bool pass = passes_filter(world, name, activator);
            if (any && pass) {
                return true;
            }
            if (!any && !pass) {
                return false;
            }
        }
        return !any || !seen;
    }
};

} // namespace

Filter::Filter(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {}

bool Filter::passes(World& world, EntityId activator) {
    return test(world, activator) != (number("reverse_outcome") != 0);
}

bool Filter::input(World& world, std::string_view name, std::string_view, EntityId activator, EntityId) {
    if (iequals(name, "TestActivator")) {
        fire_output(world, passes(world, activator) ? "OnPass" : "OnFail", activator);
        return true;
    }
    return false;
}

bool passes_filter(World& world, std::string_view filter, EntityId activator) {
    for (const EntityId id : world.find_by_name(filter)) {
        if (auto* f = dynamic_cast<Filter*>(world.entity(id))) {
            return f->passes(world, activator);
        }
    }
    return true;
}

void add_filter_classes(EntityClasses& classes) {
    classes["filter_activator_name"] = make<FilterName>();
    classes["filter_activator_class"] = make<FilterClass>();
    classes["filter_activator_inventory"] = make<FilterInventory>();
    classes["filter_activator_feat"] = make<FilterFeat>();
    classes["filter_activator_mass"] = make<FilterMass>();
    classes["filter_multi"] = make<FilterMulti>();
}

} // namespace openbl::sim
