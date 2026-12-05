#include "openbl/sim/cover_hint.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>

namespace openbl::sim {

CoverHint::CoverHint(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    const std::string_view cls = classname();
    kind_ = cls == "info_node_cover_corner" ? Kind::Corner
            : cls == "info_node_cover_low"  ? Kind::Low
            : cls == "info_node_kick_over"  ? Kind::KickOver
                                            : Kind::Med;
    // CAI_Hint::Spawn (0x102d0b60): a field left at 0 takes its kind's
    // default; the angle becomes the cosine NPCs test against.
    float range = number("target_angle_range");
    dist_min_ = number("target_dist_min");
    dist_max_ = number("target_dist_max");
    float rating = number("hint_rating");
    if (range == 0.0f) {
        range = kind_ == Kind::Corner ? 17.0f : 60.0f;
    }
    if (dist_min_ == 0.0f) {
        dist_min_ = 256.0f;
    }
    if (dist_max_ == 0.0f) {
        dist_max_ = 3.4028235e38f; // FLT_MAX
    }
    if (rating == 0.0f) {
        rating = 3.0f;
    }
    const float half = kind_ == Kind::Corner ? range + 43.0f : range * 0.5f;
    facing_dot_ = std::cos(half * 0.017453292f);
    rating_ = std::clamp(static_cast<int>(rating), 0, 6);
    // m_iGroupID: 1 to 32 is one bit; anything else every group.
    const int group = static_cast<int>(number("group_id"));
    group_ = group >= 1 && group <= 32 ? std::uint32_t{1} << (group - 1) : 0xffffffffu;
    disabled_ = number("StartHintDisabled") != 0;
}

void CoverHint::kicked(World& world, EntityId npc) {
    fire_output(world, "OnNPCKicked", npc);
    const std::string_view group = value("Group");
    if (group.empty()) {
        disabled_ = true;
    } else {
        for (EntityId h = 0; h < world.entity_count(); ++h) {
            if (auto* other = dynamic_cast<CoverHint*>(world.entity(h));
                other && formats::iequals(other->value("Group"), group)) {
                other->disabled_ = true;
            }
        }
    }
    world.touch();
}

bool CoverHint::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                      EntityId caller) {
    if (formats::iequals(name, "EnableHint") || formats::iequals(name, "DisableHint")) {
        disabled_ = formats::iequals(name, "DisableHint");
        world.touch();
        return true;
    }
    return Entity::input(world, name, parameter, activator, caller);
}

void CoverHint::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "disabled", disabled_ ? "1" : "0");
}

void CoverHint::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    disabled_ = formats::value_of(in, "disabled") == "1";
}

void add_cover_classes(EntityClasses& classes) {
    for (const char* name : {"info_node_cover_med", "info_node_cover_low", "info_node_cover_corner", "info_node_kick_over"}) {
        classes[name] = make<CoverHint>();
    }
}

} // namespace openbl::sim
