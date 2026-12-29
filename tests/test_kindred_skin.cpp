#include "openbl/game/kindred_skin.hpp"

#include <doctest/doctest.h>

using openbl::game::kindred_skin;

TEST_CASE("Kindred skin: by the template, and the named ones by their model on every map") {
    CHECK(kindred_skin(true, "VampireGeneric", "models/character/npc/common/x/x.mdl"));
    CHECK_FALSE(kindred_skin(false, "CivilianGeneric", "models/character/npc/unique/a/doris.mdl"));
    // LaCroix with a generic template, whatever the slashes and capitals.
    CHECK(kindred_skin(false, "NPCGeneric", "models/character/npc/unique/downtown/lacroix/lacroix.mdl"));
    CHECK(kindred_skin(false, "NPCGeneric", "Models\\Character\\Therese.MDL"));
    // The whole name, not a part of it.
    CHECK_FALSE(kindred_skin(false, "NPCGeneric", "models/character/ash_lookalike.mdl"));
    CHECK_FALSE(kindred_skin(false, "NPCGeneric", "models/character/eugene.mdl"));
}

TEST_CASE("Kindred skin: ghouls live, though two of their templates say Kindred") {
    CHECK_FALSE(kindred_skin(true, "VentrueGhouls", "models/character/npc/common/x/x.mdl"));
    CHECK_FALSE(kindred_skin(true, "SabbatGhoulMac10", ""));
}
