#pragma once

// Filters (filter_activator_*, filter_multi; docs/scripting/triggers.md#filters):
// entities that say whether an activator passes. Triggers that name one
// ("filtername") fire only for activators that pass it; any filter tests
// its activator on TestActivator, firing OnPass or OnFail.

#include "openbl/sim/entity.hpp"

#include <string_view>

namespace openbl::sim {

class World;

class Filter : public Entity {
public:
    Filter(EntityId id, formats::BspEntityPairs kv);

    // Whether `activator` passes: the filter's own test, reversed by
    // reverse_outcome.
    bool passes(World& world, EntityId activator);
    bool input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
               EntityId caller) override;

protected:
    // The test itself, before reverse_outcome.
    virtual bool test(World& world, EntityId activator) = 0;
};

// Whether `activator` passes the filter entity named `filter`. No such
// filter (or a name that is not one): it passes, as in Source.
bool passes_filter(World& world, std::string_view filter, EntityId activator);

} // namespace openbl::sim
