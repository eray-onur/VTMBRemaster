#pragma once

// The entity class registry's parts: each source file of classes adds its own.

#include "openbl/sim/world.hpp"

#include <memory>

namespace openbl::sim {

template <typename T>
EntityFactory make() {
    return [](EntityId id, formats::BspEntityPairs kv) -> std::unique_ptr<Entity> {
        return std::make_unique<T>(id, std::move(kv));
    };
}

void add_logic_classes(EntityClasses& classes);  // logic.cpp
void add_effect_classes(EntityClasses& classes); // effects.cpp
void add_mover_classes(EntityClasses& classes);  // movers.cpp
void add_trigger_classes(EntityClasses& classes); // triggers.cpp
void add_usable_classes(EntityClasses& classes);  // usables.cpp
void add_sound_classes(EntityClasses& classes);   // sound.cpp
void add_filter_classes(EntityClasses& classes);  // filters.cpp
void add_scripted_classes(EntityClasses& classes); // scripted.cpp
void add_prop_classes(EntityClasses& classes);     // props.cpp
void add_camera_classes(EntityClasses& classes);   // camera_track.cpp
void add_place_classes(EntityClasses& classes);    // interesting_place.cpp
void add_cover_classes(EntityClasses& classes);    // cover_hint.cpp
void add_scene_classes(EntityClasses& classes);    // scene.cpp
void add_beam_classes(EntityClasses& classes);     // beam.cpp
void add_particle_classes(EntityClasses& classes); // env_particle.cpp
void add_werewolf_classes(EntityClasses& classes); // werewolf.cpp
void add_sign_classes(EntityClasses& classes);     // signs.cpp
void add_npc_camera_classes(EntityClasses& classes); // npc_camera.cpp
void add_security_camera_classes(EntityClasses& classes); // security_camera.cpp
void add_breakable_surf_classes(EntityClasses& classes); // breakable_surf.cpp
void add_light_classes(EntityClasses& classes);    // light_dynamic.cpp
// A breakable prop broken (PropBreakableCreateAll, props.cpp): the gibs its
// model's .phy lists, `breaker` the one that broke it.
// `stand_in`: the model whose gibs it leaves when its own lists none.
void spawn_prop_gibs(World& world, const Entity& prop, EntityId breaker, std::string_view stand_in = {});
// item_*: an item lying in the world, picked up by using it (usables.cpp).
std::unique_ptr<Entity> make_item(EntityId id, formats::BspEntityPairs kv);
// The items lying about (make_item's), in the order of their ids.
const std::vector<EntityId>& item_ids(const World& world); // usables.cpp

} // namespace openbl::sim
