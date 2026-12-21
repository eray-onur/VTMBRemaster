#include "classes.hpp"

namespace openbl::sim {

const EntityClasses& entity_classes() {
    static const EntityClasses classes = [] {
        EntityClasses c;
        add_logic_classes(c);
        add_effect_classes(c);
        add_mover_classes(c);
        add_trigger_classes(c);
        add_usable_classes(c);
        add_sound_classes(c);
        add_filter_classes(c);
        add_scripted_classes(c);
        add_prop_classes(c);
        add_camera_classes(c);
        add_place_classes(c);
        add_cover_classes(c);
        add_scene_classes(c);
        add_beam_classes(c);
        add_particle_classes(c);
        add_werewolf_classes(c);
        add_sign_classes(c);
        add_npc_camera_classes(c);
        add_security_camera_classes(c);
        add_breakable_surf_classes(c);
        add_light_classes(c);
        return c;
    }();
    return classes;
}

} // namespace openbl::sim
